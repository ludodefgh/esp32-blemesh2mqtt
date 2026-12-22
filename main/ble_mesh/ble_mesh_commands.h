#pragma once
#include "ble_mesh_node.h"

void register_blemesh_action_commands();

void ble_mesh_gen_onoff_set(const std::shared_ptr<bm2mqtt_node_info>& node_info);
void ble_mesh_gen_level_set(const std::shared_ptr<bm2mqtt_node_info>& node_info);

void ble_mesh_ctl_lightness_set(int lightness_value, const device_uuid128 &uuid);
void ble_mesh_hsl_range_get(const std::shared_ptr<bm2mqtt_node_info>& node_info);
void ble_mesh_lightness_range_get(const std::shared_ptr<bm2mqtt_node_info>& node_info);
void ble_mesh_lightness_set(const std::shared_ptr<bm2mqtt_node_info>& node_info);
void ble_mesh_ctl_set(const std::shared_ptr<bm2mqtt_node_info>& node_info);
void ble_mesh_ctl_temperature_get(const std::shared_ptr<bm2mqtt_node_info>& node_info);
void ble_mesh_ctl_temperature_set(const std::shared_ptr<bm2mqtt_node_info>& node_info);
void ble_mesh_ctl_temperature_range_get(const std::shared_ptr<bm2mqtt_node_info>& node_info);

void ble_mesh_light_hsl_set(const std::shared_ptr<bm2mqtt_node_info>& node_info);

// Nordlux Smart lights (device UUID starts with "nx00") ignore SIG Set messages for their LEDs:
// the Nordlux app drives them with Light CTL Set Unacknowledged, coding the command in the fields.
//   OFF:        lightness 0,       temperature 15000, transition 0x00, delay 0x01
//   ON:         lightness 0,       temperature 10000, transition 0x00, delay 0x01
//   Brightness: lightness 1..100 % temperature 901,   transition 0x04, delay 0x01
struct nordlux_state
{
    bool on = true;
    uint8_t pct = 100;
    bool rgb_mode = false;   // false: white channel, true: RGB
    uint16_t temp = 850;     // white temperature, raw 800 (warm) .. 900 (cold)
    uint8_t r = 255, g = 255, b = 255;
    // What Home Assistant last asked for (persisted), and what to do when the light comes back on its own
    // after a power cut: see nordlux_power_policy.
    bool desired_on = true;
    uint8_t power_policy = 0;
    // Polling
    uint8_t misses = 0;         // consecutive unanswered OnOff Gets
    bool reachable = false;     // answered since the last run of misses
    int64_t last_cmd_us = 0;    // last command sent from HA
    int64_t last_reply_us = 0;  // last answer to a poll
    int64_t next_poll_us = 0;
    bool pending_off = false;   // the poll task sends it (not from the BLE callback)
    bool dirty = false;         // state changed: publish it
};
bool node_is_nordlux(const std::shared_ptr<bm2mqtt_node_info> &node);
nordlux_state &nordlux_state_for(uint16_t unicast);
void ble_mesh_nordlux_send(const std::shared_ptr<bm2mqtt_node_info> &node, uint16_t lightness, uint16_t temperature, uint8_t trans);

// Nordlux vendor message (company 0x1111) from the provisioner's vendor client; op3 is the 6-bit opcode (0x12 = colour).
esp_err_t ble_mesh_nordlux_vendor_send(uint16_t dst, uint8_t op3, const uint8_t *data, uint16_t len);

// Nordlux white temperature, raw 800 (warm) .. 900 (cold). Not kelvins: Home Assistant's
// 2700..6500 K is mapped linearly onto it.
#define NORDLUX_TEMP_MIN 800
#define NORDLUX_TEMP_MAX 900
#define NORDLUX_KELVIN_MIN 2700
#define NORDLUX_KELVIN_MAX 6500
// Nordlux colour (vendor 0xD2); brightness 0..100. Black turns the light off.
void ble_mesh_nordlux_rgb(const std::shared_ptr<bm2mqtt_node_info> &node, uint8_t r, uint8_t g, uint8_t b, uint8_t pct);

// What the ESP32 does when a Nordlux light turns itself on after mains power returns. The light's own
// OnPowerUp setting is ignored by its firmware, so the bridge polls it and switches it back off.
enum nordlux_power_policy : uint8_t
{
    NORDLUX_POWER_LAMP_DEFAULT = 0, // leave it on (the light's own behaviour)
    NORDLUX_POWER_OFF = 1,          // switch it off again if it was off before the power cut
    NORDLUX_POWER_RESTORE = 2,      // legacy alias of NORDLUX_POWER_OFF
};
const char *nordlux_power_policy_name(uint8_t p);         // option text shown in Home Assistant
int nordlux_power_policy_from_name(const char *name);     // -1 if unknown
void nordlux_set_power_policy(const std::shared_ptr<bm2mqtt_node_info> &node, uint8_t policy);
void nordlux_note_command(const std::shared_ptr<bm2mqtt_node_info> &node); // after a command from HA
// Replies to the poll, called from the BLE Mesh client callbacks.
void nordlux_on_onoff_status(const std::shared_ptr<bm2mqtt_node_info> &node, uint8_t onoff);
void nordlux_on_ctl_status(const std::shared_ptr<bm2mqtt_node_info> &node, uint16_t lightness, uint16_t temperature);
void nordlux_on_poll_timeout(const std::shared_ptr<bm2mqtt_node_info> &node);
void nordlux_start_poll_task();
