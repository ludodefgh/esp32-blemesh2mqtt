#include "nordlux.h"

#ifdef CONFIG_BLE_MESH_PROVISIONER

// Standard C/C++ libraries
#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

// ESP-IDF includes
#include "esp_ble_mesh_local_data_operation_api.h"

// Project includes
#include "ble_mesh_control.h"
#include "ble_mesh_provisioning.h"
#include "common/log_common.h"
#include "message_queue.h"
#include "mqtt/mqtt_control.h"

#define TAG "NORDLUX"

extern esp_ble_mesh_client_t ctl_cli;
extern struct mesh_network_info_store store;

// CTL Set "temperature" codes; 800 (warm) .. 900 (cold) is the white temperature.
constexpr uint16_t RAW_WARM = 800;
constexpr uint16_t RAW_COLD = 900;
constexpr uint16_t RAW_UNCHANGED = 901; // in a CTL Status: the light is in colour mode
constexpr uint16_t RAW_POWER_ON = 10000;
constexpr uint16_t RAW_POWER_OFF = 15000;
constexpr uint8_t TRANSITION_400MS = 0x04;

// The light's white range isn't in kelvin: mapped linearly onto this one.
constexpr uint16_t KELVIN_WARM = 2700;
constexpr uint16_t KELVIN_COLD = 6500;

// Sets are unacknowledged and the link is lossy: repeat them, then read the state back.
constexpr int SEND_REPEATS = 3;
constexpr int SEND_REPEAT_GAP_MS = 120;
constexpr int64_t READ_BACK_US = 2500000;
constexpr int64_t STALE_STATUS_US = 2000000; // a status this soon after a command may predate it
constexpr int64_t CONFIRM_US = 60000000; // first status after an "on" says off: lost, unless it comes this late
constexpr int64_t POLL_PERIOD_US = 15000000;

struct nordlux_command
{
    bool on = false;
    bool set_light = false; // percent and white/colour still have to be sent
    bool colour = false;
    bool is_retry = false;
    uint8_t percent = 100;
    uint16_t raw_temp = RAW_UNCHANGED;
    std::array<uint8_t, 3> rgb{};
};

struct nordlux_light
{
    bool pending = false;
    nordlux_command command; // set_light can outlive pending: an OFF overtook the light values
    bool colour_known = false; // node->hsl_h/hsl_s is the light's colour: it can't be read back
    bool lit = false;        // confirmed on by a status: a light Set doesn't turn the light on
    bool retry_on = false;   // send last_on again, once, if the read-back says off
    nordlux_command last_on;
    int64_t last_command_us = 0;
    int64_t next_poll_us = 0;
};

// Reached from the MQTT, HTTP and BTC tasks and from our own: every access holds the mutex.
static std::mutex lights_mutex;
static std::map<uint16_t, nordlux_light> lights; // by unicast address
static TaskHandle_t nordlux_task_handle = nullptr;

esp_ble_mesh_model_op_t nordlux_vendor_ops[] = {
    ESP_BLE_MESH_MODEL_OP(ESP_BLE_MESH_MODEL_OP_3(0x13, NORDLUX_CID), 0),
    ESP_BLE_MESH_MODEL_OP_END,
};
constexpr uint32_t COLOUR_SET_OPCODE = ESP_BLE_MESH_MODEL_OP_3(0x12, NORDLUX_CID);

static uint8_t lightness_to_percent(uint16_t lightness)
{
    return std::clamp<int>((lightness * 100 + 32767) / 65535, 1, 100);
}

static uint16_t kelvin_to_raw(uint16_t kelvin)
{
    return map(std::clamp(kelvin, KELVIN_WARM, KELVIN_COLD), KELVIN_WARM, KELVIN_COLD, RAW_WARM, RAW_COLD);
}

// Hue and saturation 0..65535 at full value: brightness is sent separately.
static std::array<uint8_t, 3> hue_sat_to_rgb(uint16_t hue, uint16_t saturation)
{
    const uint32_t scaled = hue * 6u;
    const int ramp = scaled % 65536;
    const int low = 255 * (65535 - saturation) / 65535;
    const uint8_t minimum = low;
    const uint8_t rising = low + (255 - low) * ramp / 65535;
    const uint8_t falling = 255 - (255 - low) * ramp / 65535;
    switch (scaled / 65536)
    {
    case 0: return {255, rising, minimum};
    case 1: return {falling, 255, minimum};
    case 2: return {minimum, 255, rising};
    case 3: return {minimum, falling, 255};
    case 4: return {rising, minimum, 255};
    default: return {255, minimum, falling};
    }
}

bool node_is_nordlux(const std::shared_ptr<bm2mqtt_node_info> &node)
{
    return node && memcmp(node->uuid.raw(), "nx00", 4) == 0;
}

void nordlux_bind_local_model(uint16_t element_addr, uint16_t app_idx)
{
    const esp_err_t err = esp_ble_mesh_provisioner_bind_app_key_to_local_model(element_addr, app_idx, NORDLUX_LOCAL_VENDOR_MODEL, NORDLUX_CID);
    if (err != ESP_OK)
    {
        LOG_ERROR(TAG, "Binding the local vendor model failed: %s", esp_err_to_name(err));
    }
}

////////////////////////////////////////////////////////
// Sending: only from nordlux_task, which can afford the gaps between repeats.

static void send_ctl(const std::shared_ptr<bm2mqtt_node_info> &node, uint16_t lightness, uint16_t raw_temp, uint8_t transition)
{
    esp_ble_mesh_client_common_param_t common = {0};
    esp_ble_mesh_light_client_set_state_t set_state = {0};
    node_manager().ble_mesh_set_msg_common(&common, node, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_SET_UNACK);
    set_state.ctl_set.op_en = true;
    set_state.ctl_set.ctl_lightness = lightness;
    set_state.ctl_set.ctl_temperature = raw_temp;
    set_state.ctl_set.ctl_delta_uv = 0;
    set_state.ctl_set.tid = store.tid++; // same one for the repeats: one transaction
    set_state.ctl_set.trans_time = transition;
    set_state.ctl_set.delay = 1;

    LOG_INFO(TAG, "0x%04X: CTL lightness=%u temperature=%u", node->unicast, lightness, raw_temp);
    for (int repeat = 0; repeat < SEND_REPEATS; ++repeat)
    {
        if (const esp_err_t err = esp_ble_mesh_light_client_set_state(&common, &set_state); err != ESP_OK)
        {
            LOG_ERROR(TAG, "CTL Set failed: %s", esp_err_to_name(err));
        }
        vTaskDelay(pdMS_TO_TICKS(SEND_REPEAT_GAP_MS));
    }
}

static void send_colour(const std::shared_ptr<bm2mqtt_node_info> &node, const std::array<uint8_t, 3> &rgb, uint8_t percent)
{
    esp_ble_mesh_elem_t *element = esp_ble_mesh_find_element(local_element_addr);
    esp_ble_mesh_model_t *model = element ? esp_ble_mesh_find_vendor_model(element, NORDLUX_CID, NORDLUX_LOCAL_VENDOR_MODEL) : nullptr;
    if (!model)
    {
        LOG_ERROR(TAG, "Local vendor model not found");
        return;
    }

    esp_ble_mesh_msg_ctx_t ctx = {};
    ctx.net_idx = store.net_idx;
    ctx.app_idx = store.app_idx;
    ctx.addr = node->unicast;
    ctx.send_ttl = MSG_SEND_TTL;
    uint8_t data[] = {rgb[0], rgb[1], rgb[2], 0, 0, TRANSITION_400MS, 0, percent};

    LOG_INFO(TAG, "0x%04X: colour %u,%u,%u at %u%%", node->unicast, rgb[0], rgb[1], rgb[2], percent);
    for (int repeat = 0; repeat < SEND_REPEATS; ++repeat)
    {
        if (const esp_err_t err = esp_ble_mesh_server_model_send_msg(model, &ctx, COLOUR_SET_OPCODE, sizeof(data), data); err != ESP_OK)
        {
            LOG_ERROR(TAG, "Colour Set failed: %s", esp_err_to_name(err));
        }
        vTaskDelay(pdMS_TO_TICKS(SEND_REPEAT_GAP_MS));
    }
}

static void send_command(const std::shared_ptr<bm2mqtt_node_info> &node, const nordlux_command &command, bool was_lit)
{
    if (!command.on)
    {
        send_ctl(node, 0, RAW_POWER_OFF, 0);
        return;
    }
    if (!was_lit || !command.set_light)
    {
        send_ctl(node, 0, RAW_POWER_ON, 0);
    }
    if (!command.set_light)
        return;

    if (command.colour)
    {
        send_colour(node, command.rgb, command.percent);
    }
    else
    {
        send_ctl(node, command.percent, command.raw_temp, TRANSITION_400MS);
    }
}

// CTL Get is acknowledged, so it goes through the queue like any other Get.
static void enqueue_state_get(const std::shared_ptr<bm2mqtt_node_info> &node, uint8_t tries)
{
    message_queue().enqueue(node, message_payload{
                                      .send = [](std::shared_ptr<bm2mqtt_node_info> &node)
                                      {
                                          esp_ble_mesh_client_common_param_t common = {0};
                                          esp_ble_mesh_light_client_get_state_t get_state = {0};
                                          node_manager().ble_mesh_set_msg_common(&common, node, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_GET);
                                          if (esp_ble_mesh_light_client_get_state(&common, &get_state) != ESP_OK)
                                          {
                                              LOG_ERROR(TAG, "CTL Get failed");
                                          }
                                      },
                                      .opcode = ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_GET,
                                      .retries_left = tries,
                                  });
}

static void service_light(uint16_t unicast)
{
    auto node = node_manager().get_node(unicast);
    bool send = false;
    bool poll = false;
    bool was_lit = false;
    uint8_t poll_tries = 1; // polled again anyway
    nordlux_command command;
    {
        std::lock_guard<std::mutex> lock(lights_mutex);
        if (!node_is_nordlux(node))
        {
            lights.erase(unicast); // unprovisioned
            return;
        }
        nordlux_light &light = lights[unicast];
        const int64_t now = esp_timer_get_time();
        if (light.pending)
        {
            send = true;
            command = light.command;
            was_lit = light.lit;
            light.pending = false;
            light.retry_on = command.on && !command.is_retry;
            if (command.on)
            {
                light.last_on = command;
                light.command.set_light = false;
            }
            else
            {
                light.lit = false;
            }
            light.last_command_us = now;
        }
        else if (now >= light.next_poll_us)
        {
            poll = true;
            if (light.retry_on)
                poll_tries = 3; // an "on" is waiting to be confirmed
            light.next_poll_us = now + POLL_PERIOD_US;
        }
    }

    if (send)
    {
        send_command(node, command, was_lit);
        std::lock_guard<std::mutex> lock(lights_mutex);
        nordlux_light &light = lights[unicast];
        light.last_command_us = esp_timer_get_time();
        light.next_poll_us = light.last_command_us + READ_BACK_US;
    }
    else if (poll)
    {
        enqueue_state_get(node, poll_tries);
    }
}

static void nordlux_task(void *)
{
    while (true)
    {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
        std::vector<uint16_t> addresses;
        {
            std::lock_guard<std::mutex> lock(lights_mutex);
            for (const auto &[unicast, light] : lights)
                addresses.push_back(unicast);
        }
        for (const uint16_t unicast : addresses)
            service_light(unicast);
    }
}

////////////////////////////////////////////////////////

void nordlux_attach(const std::shared_ptr<bm2mqtt_node_info> &node)
{
    if (node->features == 0)
        return; // composition not received yet: must stay recognisable as unconfigured

    if (!(node->features & FEATURE_LIGHT_HSL))
        node_manager().mark_node_info_dirty();
    node->features |= FEATURE_LIGHT_HSL; // colour, although it has no HSL Server
    node->min_lightness = node->min_hue = node->min_saturation = 0;
    node->max_lightness = node->max_hue = node->max_saturation = 65535;
    node->min_temp = KELVIN_WARM;
    node->max_temp = KELVIN_COLD;
    if (node->hsl_l == 0)
    {
        node->hsl_l = 65535; // unknown until the light is seen on; 0 would mean "off"
    }
    if (node->color_mode == color_mode_t::brightness)
    {
        node->color_mode = color_mode_t::color_temp;
    }

    std::lock_guard<std::mutex> lock(lights_mutex);
    lights.try_emplace(node->unicast);
    if (!nordlux_task_handle && xTaskCreate(nordlux_task, "nordlux", 4096, nullptr, 4, &nordlux_task_handle) != pdPASS)
    {
        LOG_ERROR(TAG, "Failed to create the task");
    }
}

void nordlux_attach_known_lights()
{
    node_manager().for_each_node([](std::shared_ptr<bm2mqtt_node_info> &node)
                                 {
        if (node_is_nordlux(node))
            nordlux_attach(node); });
}

static void submit(uint16_t unicast, const nordlux_command &command)
{
    std::lock_guard<std::mutex> lock(lights_mutex);
    nordlux_light &light = lights[unicast];
    // A plain on/off must not drop a brightness/colour that is still waiting to be sent.
    if (command.set_light)
        light.command = command;
    else
        light.command.on = command.on;
    light.command.is_retry = false;
    light.pending = true;
    if (nordlux_task_handle)
    {
        xTaskNotifyGive(nordlux_task_handle);
    }
}

void nordlux_send_onoff(const std::shared_ptr<bm2mqtt_node_info> &node)
{
    submit(node->unicast, {.on = node->onoff != 0});
}

void nordlux_send_light(const std::shared_ptr<bm2mqtt_node_info> &node, bool colour_requested)
{
    bool colour_known;
    {
        std::lock_guard<std::mutex> lock(lights_mutex);
        nordlux_light &light = lights[node->unicast];
        light.colour_known = node->color_mode == color_mode_t::hs && (colour_requested || light.colour_known);
        colour_known = light.colour_known;
    }

    const bool colour_mode = node->color_mode == color_mode_t::hs;
    node->onoff = node->hsl_l > 0;
    nordlux_command command;
    command.on = node->onoff;
    command.set_light = command.on;
    command.colour = colour_mode && colour_known;
    command.percent = lightness_to_percent(node->hsl_l);
    command.raw_temp = !colour_mode && node->curr_temp ? kelvin_to_raw(node->curr_temp) : RAW_UNCHANGED;
    command.rgb = hue_sat_to_rgb(node->hsl_h, node->hsl_s);
    submit(node->unicast, command);
}

// Brightness and white/colour from a status, compared in the light's own units so rounding
// doesn't show up as a change.
static bool sync_light_values(const std::shared_ptr<bm2mqtt_node_info> &node, uint16_t lightness, uint16_t temperature)
{
    bool changed = false;
    if (lightness > 0 && lightness <= 100 && lightness_to_percent(node->hsl_l) != lightness)
    {
        node->hsl_l = lightness * 65535 / 100;
        changed = true;
    }
    if (temperature == RAW_UNCHANGED && node->color_mode != color_mode_t::hs)
    {
        node->color_mode = color_mode_t::hs; // the colour itself can't be read: keep the last one sent
        changed = true;
    }
    else if (temperature >= RAW_WARM && temperature <= RAW_COLD)
    {
        if (node->color_mode != color_mode_t::color_temp || node->curr_temp == 0 || kelvin_to_raw(node->curr_temp) != temperature)
        {
            node->color_mode = color_mode_t::color_temp;
            node->curr_temp = map(temperature, RAW_WARM, RAW_COLD, KELVIN_WARM, KELVIN_COLD);
            changed = true;
        }
    }
    return changed;
}

void nordlux_on_ctl_status(const std::shared_ptr<bm2mqtt_node_info> &node, uint16_t lightness, uint16_t temperature)
{
    const bool on = lightness > 0;
    bool light_unsent;
    {
        std::lock_guard<std::mutex> lock(lights_mutex);
        nordlux_light &light = lights[node->unicast];
        if (light.pending || (light.last_command_us && esp_timer_get_time() - light.last_command_us < STALE_STATUS_US))
            return;
        light.lit = on;
        const bool lost = !on && light.retry_on && esp_timer_get_time() - light.last_command_us < CONFIRM_US;
        light.retry_on = false;
        if (lost)
        {
            LOG_WARN(TAG, "0x%04X: still off, sending the command again", node->unicast);
            light.command = light.last_on;
            light.command.is_retry = true;
            light.pending = true;
            xTaskNotifyGive(nordlux_task_handle);
            return;
        }
        if (on && light.command.set_light)
        {
            light.command.set_light = false; // switched on from elsewhere: show its real state
            light.colour_known = false;
        }
        light_unsent = light.command.set_light;
        if (temperature != RAW_UNCHANGED && !light_unsent)
            light.colour_known = false; // white now: a later colour would come from elsewhere
    }

    bool changed = (node->onoff != 0) != on;
    node->onoff = on;
    // Otherwise Home Assistant already shows the values the next "on" will send.
    if (!light_unsent && sync_light_values(node, lightness, temperature))
    {
        changed = true;
    }

    if (changed)
    {
        message_queue().enqueue(node, message_payload{
                                          .send = [](std::shared_ptr<bm2mqtt_node_info> &node)
                                          { mqtt_node_send_status(node); },
                                          .opcode = STATUS_PUBLISH_OPCODE,
                                          .retries_left = 0,
                                          .type = message_type_t::mqtt_message,
                                      });
    }
}

#endif // CONFIG_BLE_MESH_PROVISIONER
