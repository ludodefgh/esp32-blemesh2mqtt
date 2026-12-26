#pragma once
#include <cstdint>
#include <memory>

#include "ble_mesh_node.h"

// Nordlux Smart lights (documentation/NORDLUX.md) ignore the SIG light Sets: they reuse Light CTL
// Set Unacknowledged as a command channel, and a vendor message for colour. They are presented to
// the rest of the bridge as a regular CTL + HSL light; only sending and reading state differ.
constexpr uint16_t NORDLUX_CID = 0x1111;
constexpr uint16_t NORDLUX_LOCAL_VENDOR_MODEL = 0x3334; // our own client model

#ifdef CONFIG_BLE_MESH_PROVISIONER
// Ops our local Nordlux vendor model receives.
extern esp_ble_mesh_model_op_t nordlux_vendor_ops[];

bool node_is_nordlux(const std::shared_ptr<bm2mqtt_node_info> &node);

// Binds the AppKey to our local Nordlux vendor model; idempotent, so safe on every boot.
void nordlux_bind_local_model(uint16_t element_addr, uint16_t app_idx);

// Declares the light's real capabilities on its node and starts polling its state.
void nordlux_attach(const std::shared_ptr<bm2mqtt_node_info> &node);
// At boot, before MQTT starts: discovery must already describe the real capabilities.
void nordlux_attach_known_lights();

// Send the node's current on/off, or its current brightness + white/colour. Never block.
// colour_requested: the colour itself was set, not just the brightness.
void nordlux_send_onoff(const std::shared_ptr<bm2mqtt_node_info> &node);
void nordlux_send_light(const std::shared_ptr<bm2mqtt_node_info> &node, bool colour_requested);

void nordlux_on_ctl_status(const std::shared_ptr<bm2mqtt_node_info> &node, uint16_t lightness, uint16_t temperature);
#else
// The Companion edition has no provisioned nodes.
inline bool node_is_nordlux(const std::shared_ptr<bm2mqtt_node_info> &) { return false; }
inline void nordlux_attach(const std::shared_ptr<bm2mqtt_node_info> &) {}
inline void nordlux_attach_known_lights() {}
inline void nordlux_send_onoff(const std::shared_ptr<bm2mqtt_node_info> &) {}
inline void nordlux_send_light(const std::shared_ptr<bm2mqtt_node_info> &, bool) {}
inline void nordlux_on_ctl_status(const std::shared_ptr<bm2mqtt_node_info> &, uint16_t, uint16_t) {}
#endif
