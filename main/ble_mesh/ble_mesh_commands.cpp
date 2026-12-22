#include "ble_mesh_commands.h"

// Standard C/C++ libraries
#include <esp_console.h>
#include <esp_err.h>
#include <map>
#include <vector>
#include <mutex>
#include "esp_timer.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Third-party libraries
#include <argtable3/argtable3.h>

// Project includes
#include "device_uuid128.h"
#include "ble_mesh_node.h"
#include "ble_mesh_provisioning.h"
#include "common/log_common.h"
#include "debug/console_cmd.h"
#include "debug/debug_commands_registry.h"
#include "debug_console_common.h"
#include "message_queue.h"
#include "mqtt/mqtt_control.h"

#define TAG "MESH_COMMANDS"

extern esp_ble_mesh_client_t config_client;
extern esp_ble_mesh_client_t onoff_client;
extern esp_ble_mesh_client_t level_client;
extern esp_ble_mesh_client_t lightness_cli;
extern esp_ble_mesh_client_t hsl_cli;
extern esp_ble_mesh_client_t ctl_cli;

extern struct mesh_network_info_store store;

long map(long x, long in_min, long in_max, long out_min, long out_max)
{
    // A node can report a degenerate range (min == max) — avoid dividing by zero.
    if (in_max == in_min)
        return out_min;
    return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}

void ble_mesh_ctl_set(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    node_info->color_mode = color_mode_t::color_temp;
    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [](std::shared_ptr<bm2mqtt_node_info> &node_info) // shared_ptr captured by value, keeps node alive
                                {
                                    LOG_WARN(TAG, "[ble_mesh_ctl_set] Setting CTL for node 0x%04X", node_info->unicast);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_light_client_set_state_t set_state_light = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_SET);

                                    set_state_light.ctl_set.ctl_temperature = node_info->curr_temp;
                                    set_state_light.ctl_set.ctl_lightness = node_info->hsl_l;
                                    set_state_light.ctl_set.ctl_delta_uv = 0;
                                    set_state_light.ctl_set.op_en = false;
                                    set_state_light.ctl_set.delay = 0;
                                    set_state_light.ctl_set.tid = store.tid++; // Transaction ID (should increment on each new transaction)
                                    esp_ble_mesh_light_client_set_state(&common, &set_state_light);
                                },
                                .opcode = ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_SET,
                                .retries_left = 3,
                            });
}

void ble_mesh_ctl_temperature_set(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    LOG_INFO(TAG, "Setting CTL Temperature for node 0x%04X", node_info->unicast);
    node_info->color_mode = color_mode_t::color_temp;

    esp_ble_mesh_client_common_param_t common = {0};
    esp_ble_mesh_light_client_set_state_t set_state_light = {0};

    node_manager().ble_mesh_set_msg_common(&common, node_info, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_TEMPERATURE_SET_UNACK);
    common.ctx.addr = node_info->unicast + node_info->light_ctl_temp_offset;

    set_state_light.ctl_temperature_set.ctl_temperature = node_info->curr_temp;
    set_state_light.ctl_temperature_set.ctl_delta_uv = 0;
    set_state_light.ctl_temperature_set.op_en = false;
    set_state_light.ctl_temperature_set.delay = 0;
    set_state_light.ctl_temperature_set.tid = store.tid++; // Transaction ID (should increment on each new transaction)
    int err = esp_ble_mesh_light_client_set_state(&common, &set_state_light);
    if (err)
    {
        LOG_ERROR(TAG, "failed");
    }
}

void ble_mesh_light_hsl_set(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [](std::shared_ptr<bm2mqtt_node_info> &node_info) // shared_ptr captured by value, keeps node alive
                                {
                                    LOG_WARN(TAG, "[ble_mesh_light_hsl_set] Setting HSL for node 0x%04X", node_info->unicast);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_light_client_set_state_t set_state = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, hsl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_HSL_SET);

                                    node_info->color_mode = color_mode_t::hs;
                                    set_state.hsl_set.hsl_hue = node_info->hsl_h;
                                    set_state.hsl_set.hsl_saturation = node_info->hsl_s;
                                    // In HSL color space, L=0.5 (half of max) is the pure saturated color.
                                    // Scale HA range [0, max_lightness] → [0, max_lightness/2] at send time.
                                    // CTL mode sends hsl_l as-is and gets the full brightness range.
                                    set_state.hsl_set.hsl_lightness = node_info->max_lightness > 0
                                        ? (uint16_t)((uint32_t)node_info->hsl_l * (node_info->max_lightness / 2) / node_info->max_lightness)
                                        : node_info->hsl_l;
                                    set_state.hsl_set.op_en = false;
                                    set_state.hsl_set.delay = 0;
                                    set_state.hsl_set.tid = store.tid++; // Transaction ID (should increment on each new transaction)
                                    esp_err_t err = esp_ble_mesh_light_client_set_state(&common, &set_state);
                                    if (err)
                                    {
                                        LOG_ERROR(TAG, "Call to esp_ble_mesh_light_client_set_state failed");
                                    }
                                },
                                .opcode = ESP_BLE_MESH_MODEL_OP_LIGHT_HSL_SET,
                                .retries_left = 3,
                            });
}

void ble_mesh_gen_onoff_set(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [](std::shared_ptr<bm2mqtt_node_info> &node_info) // shared_ptr captured by value, keeps node alive
                                {
                                    LOG_WARN(TAG, "[gen_onoff_set] Generic on/off model for node 0x%04X", node_info->unicast);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_generic_client_set_state_t set_state = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, onoff_client.model, ESP_BLE_MESH_MODEL_OP_GEN_ONOFF_SET);
                                    set_state.onoff_set.op_en = false;
                                    set_state.onoff_set.onoff = node_info->onoff;
                                    set_state.onoff_set.tid = store.tid++;
                                    esp_err_t err = esp_ble_mesh_generic_client_set_state(&common, &set_state);
                                    if (err)
                                    {
                                        LOG_ERROR(TAG, "call to esp_ble_mesh_config_client_set_state failed");
                                    }
                                },
                                .opcode = ESP_BLE_MESH_MODEL_OP_GEN_ONOFF_SET,
                                .retries_left = 3,
                            });
}

void ble_mesh_gen_level_set(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [](std::shared_ptr<bm2mqtt_node_info> &node_info)
                                {
                                    LOG_INFO(TAG, "[gen_level_set] Generic Level for node 0x%04X: %d", node_info->unicast, node_info->level);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_generic_client_set_state_t set_state = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, level_client.model, ESP_BLE_MESH_MODEL_OP_GEN_LEVEL_SET);
                                    set_state.level_set.op_en = false;
                                    set_state.level_set.level = node_info->level;
                                    set_state.level_set.tid = store.tid++;
                                    esp_err_t err = esp_ble_mesh_generic_client_set_state(&common, &set_state);
                                    if (err)
                                    {
                                        LOG_ERROR(TAG, "ble_mesh_gen_level_set failed: %d", err);
                                    }
                                },
                                .opcode = ESP_BLE_MESH_MODEL_OP_GEN_LEVEL_SET,
                                .retries_left = 3,
                            });
}

typedef struct
{
    struct arg_int *temperature;
    struct arg_end *end;
} ble_mesh_ctl_temperature_set_args_t;
ble_mesh_ctl_temperature_set_args_t ctl_temperature_set_args;

typedef struct
{
    struct arg_int *lightness;
    struct arg_end *end;
} ble_mesh_ctl_lightness_set_args_t;
ble_mesh_ctl_lightness_set_args_t ctl_lightness_set_args;

int ble_mesh_hsl_range_get(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **)&node_index_args);

    if (nerrors != 0)
    {
        arg_print_errors(stderr, node_index_args.end, argv[0]);
        return 1;
    }

    if (auto node_info = node_manager().get_node(node_index_args.node_index->ival[0]); node_info && node_info->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        ble_mesh_hsl_range_get(node_info);
    }
    return 0;
}

void ble_mesh_hsl_range_get(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    esp_ble_mesh_client_common_param_t common = {0};
    esp_ble_mesh_light_client_get_state_t get_state_light = {0};

    node_manager().ble_mesh_set_msg_common(&common, node_info, hsl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_HSL_RANGE_GET);
    int err = esp_ble_mesh_light_client_get_state(&common, &get_state_light);
    if (err)
    {
        LOG_ERROR(TAG, "failed");
    }
}

int ble_mesh_lightness_range_get(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **)&node_index_args);

    if (nerrors != 0)
    {
        arg_print_errors(stderr, node_index_args.end, argv[0]);
        return 1;
    }

    if (auto node_info = node_manager().get_node(node_index_args.node_index->ival[0]); node_info && node_info->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        ble_mesh_lightness_range_get(node_info);
    }
    return 0;
}

void ble_mesh_lightness_range_get(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    esp_ble_mesh_client_common_param_t common = {0};
    esp_ble_mesh_light_client_get_state_t get_state_light = {0};

    node_manager().ble_mesh_set_msg_common(&common, node_info, lightness_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_LIGHTNESS_RANGE_GET);
    int err = esp_ble_mesh_light_client_get_state(&common, &get_state_light);
    if (err)
    {
        LOG_ERROR(TAG, "failed");
    }
}

int ble_mesh_ctl_temperature_get(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **)&node_index_args);

    if (nerrors != 0)
    {
        arg_print_errors(stderr, node_index_args.end, argv[0]);
        return 1;
    }

    if (auto node_info = node_manager().get_node(node_index_args.node_index->ival[0]); node_info && node_info->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        ble_mesh_ctl_temperature_get(node_info);
    }
    return 0;
}

void ble_mesh_ctl_temperature_get(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    esp_ble_mesh_client_common_param_t common = {0};
    esp_ble_mesh_light_client_get_state_t get_state_light = {0};

    node_manager().ble_mesh_set_msg_common(&common, node_info, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_TEMPERATURE_GET);
    common.ctx.addr = node_info->unicast + node_info->light_ctl_temp_offset;
    int err = esp_ble_mesh_light_client_get_state(&common, &get_state_light);
    if (err)
    {
        LOG_ERROR(TAG, "failed");
    }
}

int ble_mesh_ctl_temperature_range_get(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **)&node_index_args);

    if (nerrors != 0)
    {
        arg_print_errors(stderr, node_index_args.end, argv[0]);
        return 1;
    }

    if (auto node_info = node_manager().get_node(node_index_args.node_index->ival[0]); node_info && node_info->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        ble_mesh_ctl_temperature_range_get(node_info);
    }
    return 0;
}

void ble_mesh_ctl_temperature_range_get(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    esp_ble_mesh_client_common_param_t common = {0};
    esp_ble_mesh_light_client_get_state_t get_state_light = {0};

    node_manager().ble_mesh_set_msg_common(&common, node_info, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_TEMPERATURE_RANGE_GET);
    common.ctx.addr = node_info->unicast;

    int err = esp_ble_mesh_light_client_get_state(&common, &get_state_light);
    if (err)
    {
        LOG_ERROR(TAG, "failed");
    }
}

int ble_mesh_ctl_get(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **)&node_index_args);

    if (nerrors != 0)
    {
        arg_print_errors(stderr, node_index_args.end, argv[0]);
        return 1;
    }

    if (auto node_info = node_manager().get_node(node_index_args.node_index->ival[0]); node_info && node_info->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        esp_ble_mesh_client_common_param_t common = {0};
        esp_ble_mesh_light_client_get_state_t get_state_light = {0};

        node_manager().ble_mesh_set_msg_common(&common, node_info, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_GET);
        int err = esp_ble_mesh_light_client_get_state(&common, &get_state_light);
        if (err)
        {
            LOG_ERROR(TAG, "ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_GET Get failed");
        }
    }
    return 0;
}

int ble_mesh_ctl_lightness_set(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **)&ctl_lightness_set_args);

    if (nerrors != 0)
    {
        arg_print_errors(stderr, ctl_lightness_set_args.end, argv[0]);
        return 1;
    }

    if (auto node_info = node_manager().get_node(0); node_info && node_info->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        node_info->hsl_l = ctl_lightness_set_args.lightness->ival[0];
        ble_mesh_lightness_set(node_info);
    }
    return 0;
}

void ble_mesh_ctl_lightness_set(int lightness_value, const device_uuid128 &uuid)
{
    if (auto node_info = node_manager().get_node(uuid); node_info && node_info->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        node_info->hsl_l = lightness_value;
        ble_mesh_lightness_set(node_info);
    }
}

void ble_mesh_lightness_set(const std::shared_ptr<bm2mqtt_node_info>& node_info)
{
    if (!node_info)
        return;

    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [](std::shared_ptr<bm2mqtt_node_info> &node_info) // shared_ptr captured by value, keeps node alive
                                {
                                    LOG_WARN(TAG, "Setting Lightness for node 0x%04X", node_info->unicast);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_light_client_set_state_t set_state_light = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, lightness_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_LIGHTNESS_SET);
                                    common.ctx.addr = node_info->unicast;

                                    set_state_light.lightness_set.lightness = node_info->hsl_l;
                                    set_state_light.lightness_set.op_en = false;
                                    set_state_light.lightness_set.delay = 0;
                                    set_state_light.lightness_set.tid = store.tid++;
                                    int err = esp_ble_mesh_light_client_set_state(&common, &set_state_light);
                                    if (err)
                                    {
                                        LOG_ERROR(TAG, "ESP_BLE_MESH_MODEL_OP_LIGHT_LIGHTNESS_SET Set failed");
                                    }
                                },
                                .opcode = ESP_BLE_MESH_MODEL_OP_LIGHT_LIGHTNESS_SET,
                                .retries_left = 3,
                            });
}

int ble_mesh_ctl_temperature_set(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **)&ctl_temperature_set_args);

    if (nerrors != 0)
    {
        arg_print_errors(stderr, ctl_temperature_set_args.end, argv[0]);
        return 1;
    }

    if (auto node_info = node_manager().get_node(0); node_info && node_info->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        esp_ble_mesh_client_common_param_t common = {0};
        esp_ble_mesh_light_client_set_state_t set_state_light = {0};

        node_manager().ble_mesh_set_msg_common(&common, node_info, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_TEMPERATURE_SET_UNACK);
        common.ctx.addr = node_info->unicast + node_info->light_ctl_temp_offset;

        set_state_light.ctl_temperature_set.ctl_temperature = ctl_temperature_set_args.temperature->ival[0];
        set_state_light.ctl_temperature_set.ctl_delta_uv = 0;
        set_state_light.ctl_temperature_set.op_en = false;
        set_state_light.ctl_temperature_set.delay = 0;
        set_state_light.ctl_temperature_set.tid = store.tid++;
        int err = esp_ble_mesh_light_client_set_state(&common, &set_state_light);
        if (err)
        {
            LOG_ERROR(TAG, "ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_TEMPERATURE_SET Get failed");
        }
    }
    return 0;
}


// ---- Nordlux Smart (see ble_mesh_commands.h) ----
bool node_is_nordlux(const std::shared_ptr<bm2mqtt_node_info> &node)
{
    return node && memcmp(node->uuid.raw(), "nx00", 4) == 0;
}

static void nordlux_load(uint16_t unicast, nordlux_state &st);

nordlux_state &nordlux_state_for(uint16_t unicast)
{
    static std::map<uint16_t, nordlux_state> states;
    static std::mutex m;
    std::lock_guard<std::mutex> lock(m);
    auto it = states.find(unicast);
    if (it == states.end())
    {
        it = states.emplace(unicast, nordlux_state{}).first;
        nordlux_load(unicast, it->second);
    }
    return it->second;
}

// ---- persisted settings (NVS namespace "nordlux"): policy p<addr>, desired on/off d<addr>
static void nordlux_load(uint16_t unicast, nordlux_state &st)
{
    nvs_handle_t h;
    if (nvs_open("nordlux", NVS_READONLY, &h) != ESP_OK)
        return;
    char key[8];
    uint8_t v;
    snprintf(key, sizeof(key), "p%04x", unicast);
    if (nvs_get_u8(h, key, &v) == ESP_OK && v <= NORDLUX_POWER_RESTORE)
        st.power_policy = v;
    snprintf(key, sizeof(key), "d%04x", unicast);
    if (nvs_get_u8(h, key, &v) == ESP_OK)
        st.desired_on = v != 0;
    nvs_close(h);
}

static void nordlux_save(uint16_t unicast, const nordlux_state &st)
{
    nvs_handle_t h;
    if (nvs_open("nordlux", NVS_READWRITE, &h) != ESP_OK)
        return;
    char key[8];
    snprintf(key, sizeof(key), "p%04x", unicast);
    nvs_set_u8(h, key, st.power_policy);
    snprintf(key, sizeof(key), "d%04x", unicast);
    nvs_set_u8(h, key, st.desired_on ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
}

const char *nordlux_power_policy_name(uint8_t p)
{
    switch (p)
    {
    case NORDLUX_POWER_OFF:
    case NORDLUX_POWER_RESTORE:
        return "Turn off";
    default:
        return "Stay on";
    }
}

int nordlux_power_policy_from_name(const char *name)
{
    if (!name)
        return -1;
    for (uint8_t p = 0; p <= NORDLUX_POWER_OFF; p++)
        if (strcmp(name, nordlux_power_policy_name(p)) == 0)
            return p;
    if (strcmp(name, "off") == 0)
        return NORDLUX_POWER_OFF;
    if (strcmp(name, "restore") == 0)
        return NORDLUX_POWER_RESTORE;
    if (strcmp(name, "on") == 0)
        return NORDLUX_POWER_LAMP_DEFAULT;
    return -1;
}

void nordlux_set_power_policy(const std::shared_ptr<bm2mqtt_node_info> &node, uint8_t policy)
{
    if (!node || policy > NORDLUX_POWER_RESTORE)
        return;
    if (policy == NORDLUX_POWER_RESTORE)
        policy = NORDLUX_POWER_OFF; // same behaviour, see nordlux_on_onoff_status
    nordlux_state &st = nordlux_state_for(node->unicast);
    st.power_policy = policy;
    nordlux_save(node->unicast, st);
    LOG_WARN(TAG, "[nordlux] 0x%04X after a power cut: %s", node->unicast, nordlux_power_policy_name(policy));
    st.dirty = true;
}

void nordlux_note_command(const std::shared_ptr<bm2mqtt_node_info> &node)
{
    if (!node)
        return;
    nordlux_state &st = nordlux_state_for(node->unicast);
    const bool changed = st.desired_on != st.on;
    st.desired_on = st.on;
    st.last_cmd_us = esp_timer_get_time();
    st.next_poll_us = st.last_cmd_us + 2500000; // read back what the light did
    if (changed)
        nordlux_save(node->unicast, st);
}

static constexpr int64_t NORDLUX_POLL_US = 15000000;
static constexpr int64_t NORDLUX_CMD_GRACE_US = 6000000;

void nordlux_on_onoff_status(const std::shared_ptr<bm2mqtt_node_info> &node, uint8_t onoff)
{
    nordlux_state &st = nordlux_state_for(node->unicast);
    const bool on = onoff != 0;
    st.misses = 0;
    st.reachable = true;
    st.last_reply_us = esp_timer_get_time();
    const bool recent_cmd = esp_timer_get_time() - st.last_cmd_us < NORDLUX_CMD_GRACE_US;

    if (on && !recent_cmd)
    {
        // The light can only turn itself on when power returns (it has no buttons; the Nordlux app is
        // not paired any more), so an "on" nobody asked for means a power cut.
        // A power cut while it is on can't be told apart from a lossy radio link, so only an "on" after
        // it was switched off counts.
        if (st.power_policy != NORDLUX_POWER_LAMP_DEFAULT && !st.desired_on)
        {
            LOG_WARN(TAG, "[nordlux] 0x%04X is on after a power cut: switching it off (%s)", node->unicast,
                     nordlux_power_policy_name(st.power_policy));
            st.pending_off = true;
            return;
        }
    }
    if (st.on != on)
    {
        st.on = on;
        st.dirty = true;
        if (!recent_cmd)
        {
            st.desired_on = on;
            nordlux_save(node->unicast, st);
        }
    }
}

void nordlux_on_ctl_status(const std::shared_ptr<bm2mqtt_node_info> &node, uint16_t lightness, uint16_t temperature)
{
    // The light answers CTL Get far more reliably than OnOff Get, and its lightness is 0 when off.
    nordlux_on_onoff_status(node, lightness > 0 ? 1 : 0);
    nordlux_state &st = nordlux_state_for(node->unicast);
    if (lightness >= 1 && lightness <= 100 && st.pct != lightness)
    {
        st.pct = (uint8_t)lightness;
        st.dirty = true;
    }
    if (temperature == 901)
    {
        if (!st.rgb_mode)
        {
            st.rgb_mode = true; // the colour itself can't be read back: keep the last one sent
            st.dirty = true;
        }
    }
    else if (temperature >= NORDLUX_TEMP_MIN && temperature <= NORDLUX_TEMP_MAX)
    {
        if (st.rgb_mode || st.temp != temperature)
        {
            st.rgb_mode = false;
            st.temp = temperature;
            st.dirty = true;
        }
    }
}

void nordlux_on_poll_timeout(const std::shared_ptr<bm2mqtt_node_info> &node)
{
    nordlux_state &st = nordlux_state_for(node->unicast);
    if (st.misses < 255)
        st.misses++;
    if (st.misses >= 2)
        st.reachable = false;
}

static void nordlux_poll_get(const std::shared_ptr<bm2mqtt_node_info> &node)
{
    // CTL Get alone gives on/off (lightness 0), brightness, and white/RGB mode (temperature 901).
    esp_ble_mesh_client_common_param_t common2 = {0};
    esp_ble_mesh_light_client_get_state_t lget = {};
    node_manager().ble_mesh_set_msg_common(&common2, node, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_GET);
    esp_ble_mesh_light_client_get_state(&common2, &lget);
}

static void nordlux_poll_task(void *)
{
    vTaskDelay(pdMS_TO_TICKS(8000)); // let the mesh stack and MQTT come up
    for (;;)
    {
        std::vector<std::shared_ptr<bm2mqtt_node_info>> nodes;
        node_manager().for_each_node([&nodes](std::shared_ptr<bm2mqtt_node_info> &n) {
            if (n && n->unicast != ESP_BLE_MESH_ADDR_UNASSIGNED && node_is_nordlux(n))
                nodes.push_back(n);
        });
        const int64_t now = esp_timer_get_time();
        for (auto &node : nodes)
        {
            nordlux_state &st = nordlux_state_for(node->unicast);
            if (st.pending_off)
            {
                st.pending_off = false;
                ble_mesh_nordlux_send(node, 0, 15000, 0x00);
                st.on = false;
                st.last_cmd_us = esp_timer_get_time();
                st.next_poll_us = st.last_cmd_us + 2500000;
                st.dirty = true;
            }
            else if (now >= st.next_poll_us)
            {
                st.next_poll_us = now + NORDLUX_POLL_US;
                nordlux_poll_get(node);
            }
            if (st.dirty)
            {
                st.dirty = false;
                node->onoff = st.on ? 1 : 0;
                mqtt_node_send_status(node);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void nordlux_start_poll_task()
{
    static bool started = false;
    if (started)
        return;
    started = true;
    xTaskCreate(nordlux_poll_task, "nordlux_poll", 4096, nullptr, 4, nullptr);
}

void ble_mesh_nordlux_send(const std::shared_ptr<bm2mqtt_node_info> &node, uint16_t lightness, uint16_t temperature, uint8_t trans)
{
    if (!node)
        return;

    esp_ble_mesh_client_common_param_t common = {0};
    esp_ble_mesh_light_client_set_state_t set_state = {0};
    node_manager().ble_mesh_set_msg_common(&common, node, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_SET_UNACK);
    set_state.ctl_set.op_en = true;
    set_state.ctl_set.ctl_lightness = lightness;
    set_state.ctl_set.ctl_temperature = temperature;
    set_state.ctl_set.ctl_delta_uv = 0;
    set_state.ctl_set.tid = store.tid++;
    set_state.ctl_set.trans_time = trans;
    set_state.ctl_set.delay = 1;

    // Unacknowledged: nothing tells us it arrived, so send it a few times. Same TID, so the
    // light treats the repeats as one transaction.
    esp_err_t err = ESP_OK;
    for (int i = 0; i < 3; i++)
    {
        err = esp_ble_mesh_light_client_set_state(&common, &set_state);
        if (i < 2)
            vTaskDelay(pdMS_TO_TICKS(120));
    }
    LOG_WARN(TAG, "[nordlux] 0x%04X L=%u T=%u trans=0x%02X tid %u: %s", node->unicast, lightness, temperature, trans,
             set_state.ctl_set.tid, esp_err_to_name(err));
}

void ble_mesh_nordlux_rgb(const std::shared_ptr<bm2mqtt_node_info> &node, uint8_t r, uint8_t g, uint8_t b, uint8_t pct)
{
    if (!node)
        return;
    const uint8_t d[8] = {r, g, b, 0, 0, 4, 0, pct};
    esp_err_t err = ESP_OK;
    // Unacknowledged and without a TID: repeating it only sets the same colour again.
    for (int i = 0; i < 3; i++)
    {
        err = ble_mesh_nordlux_vendor_send(node->unicast, 0x12, d, sizeof(d));
        if (i < 2)
            vTaskDelay(pdMS_TO_TICKS(120));
    }
    LOG_WARN(TAG, "[nordlux] 0x%04X RGB %u,%u,%u bri %u: %s", node->unicast, r, g, b, pct, esp_err_to_name(err));
}

static struct
{
    struct arg_int *node_index;
    struct arg_int *value;
    struct arg_end *end;
} npow_args;

static int nordlux_power_cmd(int argc, char **argv)
{
    if (arg_parse(argc, argv, (void **)&npow_args) != 0)
    {
        arg_print_errors(stderr, npow_args.end, argv[0]);
        return 1;
    }
    auto node = node_manager().get_node(npow_args.node_index->ival[0]);
    if (!node || node->unicast == ESP_BLE_MESH_ADDR_UNASSIGNED || !node_is_nordlux(node))
    {
        LOG_ERROR(TAG, "No Nordlux node with index %d", npow_args.node_index->ival[0]);
        return 1;
    }
    if (npow_args.value->count)
        nordlux_set_power_policy(node, (uint8_t)npow_args.value->ival[0]);
    const nordlux_state &st = nordlux_state_for(node->unicast);
    LOG_WARN(TAG, "[nordlux_power] 0x%04X policy=%s desired=%s on=%s pct=%u mode=%s temp=%u reachable=%d misses=%u", node->unicast,
             nordlux_power_policy_name(st.power_policy), st.desired_on ? "on" : "off", st.on ? "on" : "off", st.pct,
             st.rgb_mode ? "rgb" : "white", st.temp, st.reachable, st.misses);
    return 0;
}

void register_blemesh_action_commands()
{
    /* Register commands */

    npow_args.node_index = arg_int1("n", "node", "<node_index>", "Node index");
    npow_args.value = arg_int0("v", "value", "<0|1|2>", "After a power cut: 0 leave on, 1 switch off, 2 restore (omit to show)");
    npow_args.end = arg_end(3);
    const esp_console_cmd_t npow_def = {
        .command = "nordlux_power",
        .help = "Nordlux: show state, or set what the bridge does after a power cut",
        .hint = NULL,
        .func = &nordlux_power_cmd,
        .argtable = &npow_args,
    };
    ESP_ERROR_CHECK(register_console_command(&npow_def));

    node_index_args.node_index = arg_int1("n", "node", "<node_index>", "Node index as reported by prov_list_nodes command");
    node_index_args.end = arg_end(2);

    const esp_console_cmd_t ble_mesh_hsl_range_get_cmd = {
        .command = "ble_mesh_hsl_range_get",
        .help = "Light HSL Range Get",
        .hint = NULL,
        .func = &ble_mesh_hsl_range_get,
        .argtable = &node_index_args,
    };
    ESP_ERROR_CHECK(register_console_command(&ble_mesh_hsl_range_get_cmd));

    const esp_console_cmd_t ble_mesh_lightness_range_get_cmd = {
        .command = "ble_mesh_lightness_range_get",
        .help = "Lightness Range Get",
        .hint = NULL,
        .func = &ble_mesh_lightness_range_get,
        .argtable = &node_index_args,
    };
    ESP_ERROR_CHECK(register_console_command(&ble_mesh_lightness_range_get_cmd));

    ctl_lightness_set_args.lightness = arg_int1("l", "lightness", "<lightness>", "lightness");
    ctl_lightness_set_args.end = arg_end(2);

    const esp_console_cmd_t ble_mesh_ctl_lightness_set_cmd = {
        .command = "ble_mesh_ctl_lightness_set",
        .help = "Ctl temperature Set",
        .hint = NULL,
        .func = &ble_mesh_ctl_lightness_set,
        .argtable = &ctl_lightness_set_args,
    };
    ESP_ERROR_CHECK(register_console_command(&ble_mesh_ctl_lightness_set_cmd));

    const esp_console_cmd_t ble_mesh_ctl_temperature_get_cmd = {
        .command = "ble_mesh_ctl_temperature_get",
        .help = "Clt Temperature Get",
        .hint = NULL,
        .func = &ble_mesh_ctl_temperature_get,
        .argtable = &node_index_args,
    };
    ESP_ERROR_CHECK(register_console_command(&ble_mesh_ctl_temperature_get_cmd));

    const esp_console_cmd_t ble_mesh_ctl_temperature_range_get_cmd = {
        .command = "ble_mesh_ctl_temperature_range_get",
        .help = "Ctl temperature Range Get",
        .hint = NULL,
        .func = &ble_mesh_ctl_temperature_range_get,
        .argtable = &node_index_args,
    };
    ESP_ERROR_CHECK(register_console_command(&ble_mesh_ctl_temperature_range_get_cmd));

    const esp_console_cmd_t ble_mesh_ctl_get_cmd = {
        .command = "ble_mesh_ctl_get",
        .help = "Ctl  Get",
        .hint = NULL,
        .func = &ble_mesh_ctl_get,
        .argtable = &node_index_args,
    };
    ESP_ERROR_CHECK(register_console_command(&ble_mesh_ctl_get_cmd));

    ctl_temperature_set_args.temperature = arg_int1("t", "temp", "<color_temp>", "Temperature of the color in K");
    ctl_temperature_set_args.end = arg_end(2);

    const esp_console_cmd_t ble_mesh_ctl_temperature_set_cmd = {
        .command = "ble_mesh_ctl_temperature_set",
        .help = "Ctl temperature Set",
        .hint = NULL,
        .func = &ble_mesh_ctl_temperature_set,
        .argtable = &ctl_temperature_set_args,
    };
    ESP_ERROR_CHECK(register_console_command(&ble_mesh_ctl_temperature_set_cmd));
}
REGISTER_DEBUG_COMMAND(register_blemesh_action_commands);