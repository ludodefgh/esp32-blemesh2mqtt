#include "web_server.h"

// ESP-IDF includes
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_netif.h"
#include <esp_app_desc.h>
#include <esp_ble_mesh_networking_api.h>

// Third-party libraries
#include <cJSON.h>

// Project includes
#include "ble_mesh/ble_mesh_commands.h"
#include "ble_mesh/ble_mesh_control.h"
#include "ble_mesh/ble_mesh_node.h"
#include "ble_mesh/ble_mesh_provisioning.h"
#include "common/log_common.h"
#include "common/version.h"
#include "debug/console_cmd.h"
#include "debug/websocket_logger.h"
#include "mqtt/mqtt_bridge.h"
#include "mqtt/mqtt_control.h"
#include "mqtt/mqtt_credentials.h"
#include "mqtt/mqtt_external_control.h"
#include "ota/ota_manager.h"
#include "sig_companies/company_map.h"
#include "wifi/mesh_config.h"
#include "wifi/wifi_provisioning.h"

#define TAG "WEB_SERVER"

// Store large JavaScript strings in Flash to save DRAM
static const char nodes_javascript[] =
    "<script>\n"
    "let lastSend = 0;\n"
    "let throttleDelay = 200;\n"
    "let scheduled = false;\n"
    "let pending = {};\n"
    "\n"
    "function onSliderInput(uuid, el) {\n"
    "  el.nextElementSibling.value = el.value;\n"
    "  pending.uuid = uuid;\n"
    "  pending.value = el.value;\n"
    "  scheduleSend();\n"
    "}\n"
    "\n"
    "function scheduleSend() {\n"
    "  if (scheduled) return;\n"
    "  const now = Date.now();\n"
    "  const timeSinceLast = now - lastSend;\n"
    "  const wait = Math.max(0, throttleDelay - timeSinceLast);\n"
    "  scheduled = true;\n"
    "  setTimeout(() => {\n"
    "    sendLightness(pending.uuid, pending.value);\n"
    "    lastSend = Date.now();\n"
    "    scheduled = false;\n"
    "  }, wait);\n"
    "}\n"
    "\n"
    "function sendLightness(uuid, value) {\n"
    "  fetch('/node/set_lightness', {\n"
    "    method: 'POST',\n"
    "    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },\n"
    "    body: 'uuid=' + encodeURIComponent(uuid) + '&lightness=' + encodeURIComponent(value)\n"
    "  }).catch(err => console.error('Failed to send lightness:', err));\n"
    "}\n"
    "function unprovisionNode(uuid) {"
    "fetch('/node/unprovision', {"
    "method: 'POST',"
    " headers: { 'Content-Type': 'application/x-www-form-urlencoded' },"
    "body: 'uuid=' + encodeURIComponent(uuid)"
    "}).then(() => location.reload());"
    "}"
    "\n"
    "function provisionNode(uuid) {"
    "fetch('/node/provision', {"
    " method: 'POST',"
    "  headers: { 'Content-Type': 'application/x-www-form-urlencoded' },"
    "   body: 'uuid=' + encodeURIComponent(uuid)"
    "  }).then(() => location.reload());"
    "}"
    "</script>\n";

// Global server handle for dynamic handler registration
static httpd_handle_t g_server = NULL;

esp_err_t setup_handler(httpd_req_t *req);
esp_err_t list_console_commands_handler(httpd_req_t *req);
esp_err_t reset_wifi_handler(httpd_req_t *req);
esp_err_t rename_node_handler(httpd_req_t *req);
esp_err_t node_send_mqtt_status_handler(httpd_req_t *req);
esp_err_t node_send_mqtt_discovery_handler(httpd_req_t *req);
esp_err_t ota_upload_handler(httpd_req_t *req);
esp_err_t storage_upload_handler(httpd_req_t *req);
esp_err_t ota_bundle_upload_handler(httpd_req_t *req);
esp_err_t ota_status_handler(httpd_req_t *req);
esp_err_t ota_restart_handler(httpd_req_t *req);

esp_err_t nodes_handler(httpd_req_t *req)
{
    //
    // Provisioned nodes
    //
    // Send JavaScript from Flash memory to save DRAM
    httpd_resp_send_chunk(req, nodes_javascript, -1);

    // Loop through all nodes
    // Node-only builds have no provisioner node table.
#ifdef CONFIG_BLE_MESH_PROVISIONER
    for (int i = 0; i < CONFIG_BLE_MESH_MAX_PROV_NODES; i++)
    {
        const esp_ble_mesh_node_t *node = esp_ble_mesh_provisioner_get_node_table_entry()[i];
        if (!node)
            continue;

        char uuid_str[33] = {0};
        for (int j = 0; j < 16; j++)
        {
            sprintf(uuid_str + j * 2, "%02X", node->dev_uuid[j]);
        }

        char chunk[512];
        size_t len = snprintf(chunk, sizeof(chunk),
                              "<div class='node'>"
                              "<strong>Node %d:</strong> %s<br>"
                              "Lightness: "
                              "<input type='range' min='0' max='65535' step='500' value='0' "
                              "oninput='onSliderInput(\"%s\", this)'>"
                              "<output>0</output><br>"
                              "<button onclick='unprovisionNode(\"%s\")'>Unprovision</button>"
                              "</div>",
                              i, node->name, uuid_str, uuid_str);

        httpd_resp_send_chunk(req, chunk, len);
    }
#endif

    //
    // Unprovisioned nodes
    //
    httpd_resp_send_chunk(req, "<h2>Unprovisioned Devices</h2>", -1);

    for_each_unprovisioned_node([&req](const ble2mqtt_unprovisioned_device &dev)
                                {
        char uuid_str[33] = {0};
        for (int j = 0; j < 16; j++) {
            sprintf(uuid_str + j * 2, "%02X", dev.dev_uuid[j]);
        }

        char line[512];
        snprintf(line, sizeof(line),
            "<div class='node'>"
            "<strong>UUID:</strong> %s<br>"
            "<strong>RSSI:</strong> %d<br>"
            "<button onclick='provisionNode(\"%s\")'>Provision</button>"
            "</div>", uuid_str, dev.rssi, uuid_str);

        httpd_resp_send_chunk(req, line, -1); });

    // End HTML
    httpd_resp_send_chunk(req, "</body></html>", -1);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

esp_err_t node_provision_handler(httpd_req_t *req)
{
    char buf[128] = {0};
    int recv_len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (recv_len <= 0 || recv_len >= sizeof(buf))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request size");
        return ESP_FAIL;
    }
    buf[recv_len] = '\0';

    char uuid_str[33] = {0};
    if (sscanf(buf, "uuid=%32s", uuid_str) != 1 || strlen(uuid_str) != 32)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid UUID format");
        return ESP_FAIL;
    }

    uint8_t uuid[16] = {0};
    for (int i = 0; i < 16; i++)
    {
        sscanf(uuid_str + i * 2, "%2hhx", &uuid[i]);
    }

    const device_uuid128 uuid128{uuid};
    ble_mesh_provision_device(uuid128.raw());

    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

esp_err_t node_unprovision_handler(httpd_req_t *req)
{
    char buf[128] = {0};
    int recv_len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (recv_len <= 0 || recv_len >= sizeof(buf))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request size");
        return ESP_FAIL;
    }
    buf[recv_len] = '\0';

    char uuid_str[33] = {0};
    if (sscanf(buf, "uuid=%32s", uuid_str) != 1 || strlen(uuid_str) != 32)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid UUID format");
        return ESP_FAIL;
    }

    uint8_t uuid[16] = {0};
    for (int i = 0; i < 16; i++)
    {
        sscanf(uuid_str + i * 2, "%2hhx", &uuid[i]);
    }

    const device_uuid128 uuid128{uuid};
    ble_mesh_unprovision_device(uuid128);

    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

esp_err_t node_send_mqtt_status_handler(httpd_req_t *req)
{
    char buf[128] = {0};
    int recv_len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (recv_len <= 0 || recv_len >= sizeof(buf))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request size");
        return ESP_FAIL;
    }
    buf[recv_len] = '\0';

    char uuid_str[33] = {0};
    if (sscanf(buf, "uuid=%32s", uuid_str) != 1 || strlen(uuid_str) != 32)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid UUID format");
        return ESP_FAIL;
    }

    uint8_t uuid[16] = {0};
    for (int i = 0; i < 16; i++)
    {
        sscanf(uuid_str + i * 2, "%2hhx", &uuid[i]);
    }

    const device_uuid128 uuid128{uuid};
    if (auto node_info = node_manager().get_node(uuid128))
    {
        mqtt_node_send_status(node_info);
    }

    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

esp_err_t node_send_mqtt_discovery_handler(httpd_req_t *req)
{
    char buf[128] = {0};
    int recv_len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (recv_len <= 0 || recv_len >= sizeof(buf))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request size");
        return ESP_FAIL;
    }
    buf[recv_len] = '\0';

    char uuid_str[33] = {0};
    if (sscanf(buf, "uuid=%32s", uuid_str) != 1 || strlen(uuid_str) != 32)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid UUID format");
        return ESP_FAIL;
    }

    uint8_t uuid[16] = {0};
    for (int i = 0; i < 16; i++)
    {
        sscanf(uuid_str + i * 2, "%2hhx", &uuid[i]);
    }

    const device_uuid128 uuid128{uuid};
    if (auto node_info = node_manager().get_node(uuid128))
    {
        mqtt_send_discovery(node_info);
    }

    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

esp_err_t set_lightness_handler(httpd_req_t *req)
{
    char buf[256] = {0};
    int recv_len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (recv_len <= 0 || recv_len >= sizeof(buf))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request size");
        return ESP_FAIL;
    }
    buf[recv_len] = '\0';

    char uuid_str[33] = {0};
    int lightness = -1;

    if (sscanf(buf, "uuid=%32s&lightness=%d", uuid_str, &lightness) != 2)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid parameters");
        return ESP_FAIL;
    }

    if (strlen(uuid_str) != 32 || lightness < 0 || lightness > 65535)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid params");
        return ESP_FAIL;
    }

    // Convert hex UUID string back to bytes
    uint8_t uuid[16] = {0};
    for (int i = 0; i < 16; i++)
    {
        sscanf(uuid_str + i * 2, "%2hhx", &uuid[i]);
    }

    // Node-only build always reports "not found" — no provisioner table to search.
    const esp_ble_mesh_node_t *node = NULL;
#ifdef CONFIG_BLE_MESH_PROVISIONER
    for (int i = 0; i < CONFIG_BLE_MESH_MAX_PROV_NODES; i++)
    {
        const esp_ble_mesh_node_t *n = esp_ble_mesh_provisioner_get_node_table_entry()[i];
        if (n && memcmp(n->dev_uuid, uuid, 16) == 0)
        {
            node = n;
            break;
        }
    }
#endif

    if (!node)
    {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Node not found");
        return ESP_FAIL;
    }

    // Optional: use node->unicast_addr or other data
    printf("Lightness for UUID: %s → %d\n", uuid_str, lightness);
    const device_uuid128 dev_uuid{uuid};
    ble_mesh_ctl_lightness_set(lightness, dev_uuid); // Extend this to accept node?

    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// Parse an application/x-www-form-urlencoded body into `body`, extract the `uuid=` field
// and resolve it to a provisioned node. On any failure it sends the HTTP error and returns
// nullptr; callers then parse their own remaining fields out of `body`.
static std::shared_ptr<bm2mqtt_node_info> parse_node_from_form(httpd_req_t *req, char *body, size_t body_sz)
{
    int recv_len = httpd_req_recv(req, body, body_sz - 1);
    if (recv_len <= 0 || (size_t)recv_len >= body_sz)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request size");
        return nullptr;
    }
    body[recv_len] = '\0';

    const char *p = strstr(body, "uuid=");
    char uuid_str[33] = {0};
    if (!p || sscanf(p, "uuid=%32[0-9a-fA-F]", uuid_str) != 1 || strlen(uuid_str) != 32)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid uuid");
        return nullptr;
    }

    uint8_t uuid[16] = {0};
    for (int i = 0; i < 16; i++)
        sscanf(uuid_str + i * 2, "%2hhx", &uuid[i]);

    auto node_info = node_manager().get_node(device_uuid128{uuid});
    if (!node_info || node_info->unicast == ESP_BLE_MESH_ADDR_UNASSIGNED)
    {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Node not found");
        return nullptr;
    }
    return node_info;
}

esp_err_t set_onoff_handler(httpd_req_t *req)
{
    char body[256] = {0};
    auto node_info = parse_node_from_form(req, body, sizeof(body));
    if (!node_info)
        return ESP_FAIL;

    const char *p = strstr(body, "onoff=");
    int onoff = -1;
    if (!p || sscanf(p, "onoff=%d", &onoff) != 1 || (onoff != 0 && onoff != 1))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid onoff");
        return ESP_FAIL;
    }

    node_info->onoff = (uint8_t)onoff;
    ble_mesh_gen_onoff_set(node_info);
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// Nordlux lights: one endpoint taking the same fields as Home Assistant's command.
// Form: uuid=..&state=ON|OFF&brightness=1-100&r=&g=&b=&kelvin=&power_on=0|1
esp_err_t nordlux_handler(httpd_req_t *req)
{
    char body[256] = {0};
    auto node_info = parse_node_from_form(req, body, sizeof(body));
    if (!node_info)
        return ESP_FAIL;
    if (!node_is_nordlux(node_info))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Not a Nordlux light");
        return ESP_FAIL;
    }
    auto field = [&body](const char *key, int &out) {
        char pat[16];
        snprintf(pat, sizeof(pat), "%s=", key);
        for (const char *p = strstr(body, pat); p; p = strstr(p + 1, pat))
        {
            if (p == body || p[-1] == '&')
                return sscanf(p + strlen(pat), "%d", &out) == 1;
        }
        return false;
    };
    int v = 0;
    if (field("power_on", v))
    {
        nordlux_set_power_policy(node_info, (uint8_t)v);
        mqtt_node_send_status(node_info);
    }
    cJSON *cmd = cJSON_CreateObject();
    bool any = false;
    const char *ps = strstr(body, "state=");
    if (ps && (ps == body || ps[-1] == '&'))
    {
        cJSON_AddStringToObject(cmd, "state", strncmp(ps + 6, "OFF", 3) == 0 ? "OFF" : "ON");
        any = true;
    }
    if (field("brightness", v))
    {
        cJSON_AddNumberToObject(cmd, "brightness", v);
        any = true;
    }
    int r, g, b;
    if (field("r", r) && field("g", g) && field("b", b))
    {
        cJSON *color = cJSON_AddObjectToObject(cmd, "color");
        cJSON_AddNumberToObject(color, "r", r);
        cJSON_AddNumberToObject(color, "g", g);
        cJSON_AddNumberToObject(color, "b", b);
        any = true;
    }
    if (field("kelvin", v))
    {
        cJSON_AddNumberToObject(cmd, "color_temp", v);
        any = true;
    }
    if (any)
        nordlux_handle_command(node_info, cmd);
    cJSON_Delete(cmd);
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

esp_err_t set_hsl_handler(httpd_req_t *req)
{
    char body[256] = {0};
    auto node_info = parse_node_from_form(req, body, sizeof(body));
    if (!node_info)
        return ESP_FAIL;

    const char *ph = strstr(body, "h=");
    const char *ps = strstr(body, "s=");
    const char *pl = strstr(body, "l=");
    int h = -1, s = -1, l = -1;
    if (!ph || !ps || !pl ||
        sscanf(ph, "h=%d", &h) != 1 || sscanf(ps, "s=%d", &s) != 1 || sscanf(pl, "l=%d", &l) != 1 ||
        h < 0 || h > 360 || s < 0 || s > 100 || l < 0 || l > 65535)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid hsl params");
        return ESP_FAIL;
    }

    // Same HA-range -> node-range mapping as the MQTT command path (mqtt_control.cpp).
    node_info->hsl_h = (uint16_t)map(h, 0, 360, node_info->min_hue, node_info->max_hue);
    node_info->hsl_s = (uint16_t)map(s, 0, 100, node_info->min_saturation, node_info->max_saturation);
    node_info->hsl_l = (uint16_t)(l < (int)node_info->max_lightness ? l : (int)node_info->max_lightness);
    ble_mesh_light_hsl_set(node_info);
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

esp_err_t set_temperature_handler(httpd_req_t *req)
{
    char body[256] = {0};
    auto node_info = parse_node_from_form(req, body, sizeof(body));
    if (!node_info)
        return ESP_FAIL;

    const char *p = strstr(body, "kelvin=");
    int kelvin = -1;
    if (!p || sscanf(p, "kelvin=%d", &kelvin) != 1 || kelvin <= 0 || kelvin > 65535)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid kelvin");
        return ESP_FAIL;
    }

    if (kelvin < (int)node_info->min_temp)
        kelvin = (int)node_info->min_temp;
    if (kelvin > (int)node_info->max_temp)
        kelvin = (int)node_info->max_temp;
    node_info->curr_temp = (uint16_t)kelvin;
    ble_mesh_ctl_temperature_set(node_info);
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}
esp_err_t auto_provisioning_get_handler(httpd_req_t *req);
esp_err_t auto_provisioning_set_handler(httpd_req_t *req);
esp_err_t mesh_settings_get_handler(httpd_req_t *req);
esp_err_t mesh_settings_set_handler(httpd_req_t *req);
esp_err_t mesh_settings_remove_handler(httpd_req_t *req);
esp_err_t mesh_keys_get_handler(httpd_req_t *req);
esp_err_t mesh_external_discover_handler(httpd_req_t *req);
esp_err_t mesh_external_nodes_get_handler(httpd_req_t *req);
esp_err_t mesh_external_command_handler(httpd_req_t *req);
esp_err_t mesh_external_light_handler(httpd_req_t *req);
esp_err_t mesh_external_mqtt_handler(httpd_req_t *req);
esp_err_t mesh_external_forget_handler(httpd_req_t *req);
#ifdef CONFIG_BLE_MESH_NODE
esp_err_t mesh_leave_handler(httpd_req_t *req);
#endif
#ifdef CONFIG_BM2MQTT_DEBUG_TOOLS
esp_err_t mesh_debug_status_handler(httpd_req_t *req);
esp_err_t mesh_reset_role_handler(httpd_req_t *req);
esp_err_t logs_get_handler(httpd_req_t *req);
#endif

esp_err_t system_info_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");

    uint32_t free_heap = esp_get_free_heap_size();
    uint32_t min_heap = esp_get_minimum_free_heap_size();
    uint32_t total_heap = heap_caps_get_total_size(MALLOC_CAP_DEFAULT);
    int64_t uptime_us = esp_timer_get_time();
    const esp_app_desc_t* app_desc = esp_app_get_description();

    // Use compile-time definitions for build date/time instead of app_desc
    #ifndef BUILD_DATE
    #define BUILD_DATE "unknown"
    #endif
    #ifndef BUILD_TIME
    #define BUILD_TIME "unknown"
    #endif

    char buf[768];
    snprintf(buf, sizeof(buf),
             "{ \"memory\": { \"free\": %lu, \"minimum\": %lu, \"total\": %lu, \"used\": %lu }, \"uptime\": %lld, \"version\": \"%s\", \"git_version\": \"%s\", \"project\": \"%s\", \"idf_version\": \"%s\", \"build_date\": \"%s\", \"build_time\": \"%s\", \"edition\": \"%s\", \"mesh_role\": \"%s\", \"mesh_node_addr\": %u }",
             free_heap, min_heap, total_heap, total_heap - free_heap, uptime_us, FIRMWARE_VERSION, app_desc->version, app_desc->project_name, app_desc->idf_ver, BUILD_DATE, BUILD_TIME, FIRMWARE_EDITION,
             // Lets the dashboard hide what this SKU can't do (provisioning vs. leaving a joined mesh).
#ifdef CONFIG_BLE_MESH_PROVISIONER
             "provisioner",
#else
             "node",
#endif
             (unsigned)local_element_addr);

    httpd_resp_send(req, buf, -1);
    return ESP_OK;
}

esp_err_t wifi_info_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");

    wifi_ap_record_t ap_info;
    wifi_config_t wifi_config;
    esp_netif_ip_info_t ip_info;
    uint8_t mac[6];
    char ssid[33] = "--";
    char ip_str[16] = "--";
    char netmask_str[16] = "--";
    char gateway_str[16] = "--";
    char mac_str[18] = "--";
    const char* status = "disconnected";

    // Get WiFi status
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
        strncpy(ssid, (char*)ap_info.ssid, sizeof(ssid) - 1);
        ssid[sizeof(ssid) - 1] = '\0';
        status = "connected";
        
        // Get IP information
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (netif && esp_netif_get_ip_info(netif, &ip_info) == ESP_OK) {
            esp_ip4addr_ntoa(&ip_info.ip, ip_str, sizeof(ip_str));
            esp_ip4addr_ntoa(&ip_info.netmask, netmask_str, sizeof(netmask_str));
            esp_ip4addr_ntoa(&ip_info.gw, gateway_str, sizeof(gateway_str));
        }
    } else if (esp_wifi_get_config(WIFI_IF_STA, &wifi_config) == ESP_OK && 
               strlen((char*)wifi_config.sta.ssid) > 0) {
        strncpy(ssid, (char*)wifi_config.sta.ssid, sizeof(ssid) - 1);
        ssid[sizeof(ssid) - 1] = '\0';
        status = "configured";
    }

    // Get MAC address
    if (esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK) {
        snprintf(mac_str, sizeof(mac_str), "%02x:%02x:%02x:%02x:%02x:%02x",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }

    // RSSI (only valid when connected)
    int rssi = -999;
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
        rssi = ap_info.rssi;
    }

    // TX power (in 0.25 dBm units; divide by 4 for dBm)
    int8_t tx_power_quarter = 0;
    esp_wifi_get_max_tx_power(&tx_power_quarter);
    int tx_power_dbm = tx_power_quarter / 4;

    char buf[600];
    snprintf(buf, sizeof(buf),
             "{ \"status\": \"%s\", \"ssid\": \"%s\", \"ip\": \"%s\", \"netmask\": \"%s\", \"gateway\": \"%s\", \"mac\": \"%s\", \"rssi\": %d, \"tx_power\": %d }",
             status, ssid, ip_str, netmask_str, gateway_str, mac_str, rssi, tx_power_dbm);

    httpd_resp_send(req, buf, -1);
    return ESP_OK;
}

esp_err_t wifi_power_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");

    int8_t tx_power_quarter = 0;
    esp_wifi_get_max_tx_power(&tx_power_quarter);
    int tx_power_dbm = tx_power_quarter / 4;

    wifi_ap_record_t ap_info;
    int rssi = -999;
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
        rssi = ap_info.rssi;
    }

    char buf[64];
    snprintf(buf, sizeof(buf), "{ \"tx_power\": %d, \"rssi\": %d }", tx_power_dbm, rssi);
    httpd_resp_send(req, buf, -1);
    return ESP_OK;
}

esp_err_t wifi_power_set_handler(httpd_req_t *req)
{
    char buf[64];
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body");
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    // Parse JSON: { "tx_power": <dBm> }
    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    cJSON *tx_power_item = cJSON_GetObjectItemCaseSensitive(root, "tx_power");
    if (!cJSON_IsNumber(tx_power_item)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing tx_power field");
        return ESP_FAIL;
    }

    int dbm = tx_power_item->valueint;
    cJSON_Delete(root);

    // Clamp to valid ESP-IDF range (2–20 dBm → 8–80 in quarter-dBm units)
    if (dbm < 2) dbm = 2;
    if (dbm > 20) dbm = 20;
    int8_t quarter_dbm = (int8_t)(dbm * 4);
    esp_err_t err = esp_wifi_set_max_tx_power(quarter_dbm);
    if (err != ESP_OK) {
        LOG_ERROR(TAG, "esp_wifi_set_max_tx_power(%d dBm) failed: %s", dbm, esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
        return ESP_FAIL;
    }
    LOG_INFO(TAG, "WiFi TX power set to %d dBm", dbm);

    httpd_resp_set_type(req, "application/json");
    char resp[64];
    snprintf(resp, sizeof(resp), "{ \"tx_power\": %d }", dbm);
    httpd_resp_send(req, resp, -1);
    return ESP_OK;
}

esp_err_t api_wildcard_handler(httpd_req_t *req)
{
    // Route based on URI path
    if (strstr(req->uri, "/api/system_info"))
    {
        return system_info_handler(req);
    }
    else if (strstr(req->uri, "/api/wifi_info"))
    {
        return wifi_info_handler(req);
    }
    else if (strstr(req->uri, "/api/wifi_power"))
    {
        if (req->method == HTTP_GET)
        {
            return wifi_power_get_handler(req);
        }
        else if (req->method == HTTP_POST)
        {
            return wifi_power_set_handler(req);
        }
        else
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }
    }
    else if (strstr(req->uri, "/api/console_commands"))
    {
        return list_console_commands_handler(req);
    }
    else if (strstr(req->uri, "/api/auto_provisioning"))
    {
        if (req->method == HTTP_GET)
        {
            return auto_provisioning_get_handler(req);
        }
        else if (req->method == HTTP_POST)
        {
            return auto_provisioning_set_handler(req);
        }
        else
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }
    }
    else if (strstr(req->uri, "/api/ota/upload_bundle"))
    {
        return ota_bundle_upload_handler(req);
    }
    else if (strstr(req->uri, "/api/ota/upload"))
    {
        return ota_upload_handler(req);
    }
    else if (strstr(req->uri, "/api/storage/upload"))
    {
        return storage_upload_handler(req);
    }
    else if (strstr(req->uri, "/api/ota/status"))
    {
        return ota_status_handler(req);
    }
    else if (strstr(req->uri, "/api/ota/restart"))
    {
        return ota_restart_handler(req);
    }
    else if (strstr(req->uri, "/api/reset_wifi"))
    {
        return reset_wifi_handler(req);
    }
#ifdef CONFIG_BLE_MESH_NODE
    else if (strstr(req->uri, "/api/mesh/leave"))
    {
        if (req->method != HTTP_POST)
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }
        return mesh_leave_handler(req);
    }
#endif
    else if (strstr(req->uri, "/api/mesh/settings/remove"))
    {
        if (req->method != HTTP_POST)
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }
        return mesh_settings_remove_handler(req);
    }
    else if (strstr(req->uri, "/api/mesh/settings"))
    {
        if (req->method == HTTP_GET)
        {
            return mesh_settings_get_handler(req);
        }
        else if (req->method == HTTP_POST)
        {
            return mesh_settings_set_handler(req);
        }
        else
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }
    }
    else if (strstr(req->uri, "/api/mesh/keys"))
    {
        return mesh_keys_get_handler(req);
    }
#ifdef CONFIG_BM2MQTT_DEBUG_TOOLS
    else if (strstr(req->uri, "/api/mesh/debug"))
    {
        return mesh_debug_status_handler(req);
    }
#endif
    else if (strstr(req->uri, "/api/mesh/external/nodes"))
    {
        return mesh_external_nodes_get_handler(req);
    }
    else if (strstr(req->uri, "/api/mesh/external/")
#ifdef CONFIG_BM2MQTT_DEBUG_TOOLS
             || strstr(req->uri, "/api/mesh/reset_role")
#endif
    )
    {
        // Everything else here sends mesh traffic, publishes, or restarts — POST only,
        // so a plain GET (link, <img src>) can't trigger it.
        if (req->method != HTTP_POST)
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }
        if (strstr(req->uri, "/api/mesh/external/discover"))
        {
            return mesh_external_discover_handler(req);
        }
        else if (strstr(req->uri, "/api/mesh/external/command"))
        {
            return mesh_external_command_handler(req);
        }
        else if (strstr(req->uri, "/api/mesh/external/light"))
        {
            return mesh_external_light_handler(req);
        }
        else if (strstr(req->uri, "/api/mesh/external/forget"))
        {
            return mesh_external_forget_handler(req);
        }
        else if (strstr(req->uri, "/api/mesh/external/mqtt"))
        {
            return mesh_external_mqtt_handler(req);
        }
#ifdef CONFIG_BM2MQTT_DEBUG_TOOLS
        else if (strstr(req->uri, "/api/mesh/reset_role"))
        {
            return mesh_reset_role_handler(req);
        }
#endif
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "API endpoint not found");
        return ESP_FAIL;
    }
#ifdef CONFIG_BM2MQTT_DEBUG_TOOLS
    else if (strstr(req->uri, "/api/logs"))
    {
        return logs_get_handler(req);
    }
#endif
    else
    {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "API endpoint not found");
        return ESP_FAIL;
    }
}

esp_err_t mqtt_api_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    // Extract action from URI path
    const char *action = nullptr;
    if (strstr(req->uri, "/status"))
    {
        action = "status";
    }
    else if (strstr(req->uri, "/config"))
    {
        action = "config";
    }
    else if (strstr(req->uri, "/clear"))
    {
        action = "clear";
    }
    else
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid MQTT API endpoint");
        return ESP_FAIL;
    }

    // Handle GET requests (status)
    if (req->method == HTTP_GET)
    {
        if (strcmp(action, "status") != 0)
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }

        const auto &creds = mqtt_credentials().get_credentials();
        std::string last_error = mqtt_credentials().get_last_error();
        std::string state_str = mqtt_credentials().get_connection_state_string();

        // Escape JSON strings to prevent malformed JSON
        auto escape_json_string = [](const std::string& str) -> std::string {
            std::string escaped;
            escaped.reserve(str.length() * 1.2);
            for (char c : str) {
                switch (c) {
                    case '"': escaped += "\\\""; break;
                    case '\\': escaped += "\\\\"; break;
                    case '\b': escaped += "\\b"; break;
                    case '\f': escaped += "\\f"; break;
                    case '\n': escaped += "\\n"; break;
                    case '\r': escaped += "\\r"; break;
                    case '\t': escaped += "\\t"; break;
                    default:
                        if (c < 0x20) {
                            char hex[7];
                            snprintf(hex, sizeof(hex), "\\u%04x", c);
                            escaped += hex;
                        } else {
                            escaped += c;
                        }
                        break;
                }
            }
            return escaped;
        };

        std::string state = escape_json_string(mqtt_credentials().get_connection_state_string());
        std::string broker_host = creds.is_valid() ? escape_json_string(creds.broker_host) : "";
        std::string username = creds.is_valid() ? escape_json_string(creds.username) : "";
        std::string escaped_last_error = escape_json_string(last_error);

        char buf[1024];
        snprintf(buf, sizeof(buf),
                 "{ \"state\": \"%s\", \"configured\": %s, \"broker_host\": \"%s\", \"broker_port\": %d, \"use_ssl\": %s, \"username\": \"%s\", \"last_error\": \"%s\" }",
                 state.c_str(),
                 creds.is_valid() ? "true" : "false",
                 broker_host.c_str(),
                 creds.broker_port,
                 creds.use_ssl ? "true" : "false",
                 username.c_str(),
                 escaped_last_error.c_str());

        esp_err_t result = httpd_resp_send(req, buf, strlen(buf));
        return result;
    }

    // Handle POST requests (config, clear)
    if (req->method == HTTP_POST)
    {
        if (strcmp(action, "clear") == 0)
        {
            esp_err_t err = mqtt_credentials().clear_credentials();

            // Stop MQTT client since credentials are cleared
            if (err == ESP_OK)
            {
                mqtt5_app_stop();
            }

            if (err == ESP_OK)
            {
                httpd_resp_send(req, "{ \"success\": true, \"message\": \"Credentials cleared successfully\" }", -1);
            }
            else
            {
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to clear credentials");
            }
            return ESP_OK;
        }

        if (strcmp(action, "config") == 0)
        {
            char buf[768] = {0};
            int recv_len = httpd_req_recv(req, buf, sizeof(buf) - 1);
            if (recv_len <= 0 || recv_len >= sizeof(buf))
            {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request size");
                return ESP_FAIL;
            }
            buf[recv_len] = '\0';

            // Parse JSON
            cJSON *json = cJSON_Parse(buf);
            if (!json)
            {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
                return ESP_FAIL;
            }

            mqtt_credentials_t new_creds;

            // Parse broker host
            cJSON *broker_host = cJSON_GetObjectItem(json, "broker_host");
            if (!broker_host || !cJSON_IsString(broker_host))
            {
                cJSON_Delete(json);
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing or invalid broker_host");
                return ESP_FAIL;
            }
            new_creds.broker_host = broker_host->valuestring;

            // Parse broker port
            cJSON *broker_port = cJSON_GetObjectItem(json, "broker_port");
            if (broker_port && cJSON_IsNumber(broker_port))
            {
                new_creds.broker_port = (uint16_t)broker_port->valueint;
            }
            else
            {
                new_creds.broker_port = 1883; // Default
            }

            // Parse username
            cJSON *username = cJSON_GetObjectItem(json, "username");
            if (!username || !cJSON_IsString(username))
            {
                cJSON_Delete(json);
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing or invalid username");
                return ESP_FAIL;
            }
            new_creds.username = username->valuestring;

            // Parse password
            cJSON *password = cJSON_GetObjectItem(json, "password");
            if (!password || !cJSON_IsString(password))
            {
                cJSON_Delete(json);
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing or invalid password");
                return ESP_FAIL;
            }
            new_creds.password = password->valuestring;

            // Parse SSL flag
            cJSON *use_ssl = cJSON_GetObjectItem(json, "use_ssl");
            if (use_ssl && cJSON_IsBool(use_ssl))
            {
                new_creds.use_ssl = cJSON_IsTrue(use_ssl);
            }
            else
            {
                new_creds.use_ssl = false; // Default
            }

            cJSON_Delete(json);

            // Validate credentials
            std::string error_msg;
            if (!mqtt_credentials().validate_credentials(new_creds, error_msg))
            {
                char error_response[256];
                snprintf(error_response, sizeof(error_response),
                         "{ \"error\": \"Invalid credentials: %s\" }", error_msg.c_str());
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, error_response);
                return ESP_FAIL;
            }

            // Save credentials
            esp_err_t err = mqtt_credentials().save_credentials(new_creds);
            if (err != ESP_OK)
            {
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to save credentials");
                return ESP_FAIL;
            }

            // Restart MQTT client with new credentials
            mqtt5_app_restart();

            // Send success response
            httpd_resp_send(req, "{ \"success\": true, \"message\": \"Credentials saved successfully\" }", -1);
            return ESP_OK;
        }
    }

    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request");
    return ESP_FAIL;
}

esp_err_t nodes_json_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr_chunk(req, "{ \"provisioned\": [");

    // Node-only builds have no provisioner node table — list is always empty.
#ifdef CONFIG_BLE_MESH_PROVISIONER
    bool first_node = true;
    for (int i = 0; i < CONFIG_BLE_MESH_MAX_PROV_NODES; i++)
    {
        const esp_ble_mesh_node_t *node = esp_ble_mesh_provisioner_get_node_table_entry()[i];
        if (!node)
            continue;

        char uuid_str[33];
        for (int j = 0; j < 16; j++)
            sprintf(&uuid_str[j * 2], "%02X", node->dev_uuid[j]);

        char unicast_str[6];
        sprintf(unicast_str, "%04X", node->unicast_addr);

        // Get company name and light state from node manager
        const char *company_name = "Unknown";
        const char *color_mode = "brightness";
        uint16_t features = 0;
        uint8_t onoff = 0;
        uint16_t hsl_h = 0, hsl_s = 0, hsl_l = 0;
        uint16_t min_hue = 0, max_hue = 65535;
        uint16_t min_saturation = 0, max_saturation = 65535;
        uint16_t curr_temp = 0, min_temp = 0, max_temp = 65535;
        uint16_t min_lightness = 0, max_lightness = 65535;
        if (auto node_info = node_manager().get_node(device_uuid128{node->dev_uuid}))
        {
            if (node_info->company_id != 0)
            {
                company_name = lookup_company_name(node_info->company_id);
                if (!company_name)
                    company_name = "Unknown";
            }
            color_mode = get_color_mode_string(node_info->color_mode);
            features = node_info->features;
            onoff = node_info->onoff;
            hsl_h = node_info->hsl_h;
            hsl_s = node_info->hsl_s;
            hsl_l = node_info->hsl_l;
            min_hue = node_info->min_hue;
            max_hue = node_info->max_hue;
            min_saturation = node_info->min_saturation;
            max_saturation = node_info->max_saturation;
            curr_temp = node_info->curr_temp;
            min_temp = node_info->min_temp;
            max_temp = node_info->max_temp;
            min_lightness = node_info->min_lightness;
            max_lightness = node_info->max_lightness;
        }

        char buf[768];
        snprintf(buf, sizeof(buf),
                 "%s{ \"uuid\": \"%s\", \"name\": \"%s\", \"unicast\": \"%s\", \"company\": \"%s\", "
                 "\"features\": %u, \"color_mode\": \"%s\", \"onoff\": %u, "
                 "\"hsl_h\": %u, \"hsl_s\": %u, \"hsl_l\": %u, "
                 "\"min_hue\": %u, \"max_hue\": %u, \"min_saturation\": %u, \"max_saturation\": %u, "
                 "\"curr_temp\": %u, \"min_temp\": %u, \"max_temp\": %u, "
                 "\"min_lightness\": %u, \"max_lightness\": %u }",
                 first_node ? "" : ",", uuid_str, node->name, unicast_str, company_name,
                 features, color_mode, onoff,
                 hsl_h, hsl_s, hsl_l,
                 min_hue, max_hue, min_saturation, max_saturation,
                 curr_temp, min_temp, max_temp,
                 min_lightness, max_lightness);
        // Close the object later: add the extra details first.
        size_t len = strlen(buf);
        if (len > 2 && buf[len - 1] == '}')
            buf[len - 1] = '\0';
        httpd_resp_sendstr_chunk(req, buf);
        {
            char extra[512];
            auto node_info = node_manager().get_node(device_uuid128{node->dev_uuid});
            snprintf(extra, sizeof(extra), ", \"elements\": %u, \"company_id\": %u, \"net_idx\": %u",
                     node->element_num, node_info ? node_info->company_id : 0, node->net_idx);
            httpd_resp_sendstr_chunk(req, extra);
            if (node_info && node_is_nordlux(node_info))
            {
                const nordlux_state &st = nordlux_state_for(node_info->unicast);
                const int64_t now = esp_timer_get_time();
                const int kelvin = NORDLUX_KELVIN_MIN + (st.temp - NORDLUX_TEMP_MIN) * (NORDLUX_KELVIN_MAX - NORDLUX_KELVIN_MIN) /
                                                            (NORDLUX_TEMP_MAX - NORDLUX_TEMP_MIN);
                snprintf(extra, sizeof(extra),
                         ", \"nordlux\": { \"on\": %s, \"desired_on\": %s, \"brightness\": %u, \"mode\": \"%s\", "
                         "\"temp_raw\": %u, \"kelvin\": %d, \"r\": %u, \"g\": %u, \"b\": %u, "
                         "\"power_on\": %u, \"power_on_name\": \"%s\", \"reachable\": %s, \"misses\": %u, "
                         "\"last_reply_s\": %d, \"min_kelvin\": %d, \"max_kelvin\": %d }",
                         st.on ? "true" : "false", st.desired_on ? "true" : "false", st.pct, st.rgb_mode ? "rgb" : "white",
                         st.temp, kelvin, st.r, st.g, st.b, st.power_policy, nordlux_power_policy_name(st.power_policy),
                         st.reachable ? "true" : "false", st.misses,
                         st.last_reply_us ? (int)((now - st.last_reply_us) / 1000000) : -1, NORDLUX_KELVIN_MIN, NORDLUX_KELVIN_MAX);
                httpd_resp_sendstr_chunk(req, extra);
            }
        }
        httpd_resp_sendstr_chunk(req, " }");
        first_node = false;
    }
#endif

    httpd_resp_sendstr_chunk(req, "], \"unprovisioned\": [");

    // List unprovisioned nodes
    bool first = true;
    for_each_unprovisioned_node([&](const ble2mqtt_unprovisioned_device &dev)
                                {
        char uuid_str[33];
        for (int j = 0; j < 16; j++) sprintf(&uuid_str[j * 2], "%02X", dev.dev_uuid[j]);

        char buf[256];
        snprintf(buf, sizeof(buf),
            "%s{ \"uuid\": \"%s\", \"rssi\": %d }",
            first ? "" : ",", uuid_str, dev.rssi);

        httpd_resp_sendstr_chunk(req, buf);
        first = false; });

    httpd_resp_sendstr_chunk(req, "] }");
    httpd_resp_sendstr_chunk(req, NULL); // end of response
    return ESP_OK;
}

esp_err_t list_console_commands_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");

    httpd_resp_sendstr_chunk(req, "[");
    for (size_t i = 0; i < get_registered_commands().size(); ++i)
    {
        const auto &cmd = get_registered_commands()[i];
        std::string json = "{ \"name\": \"" + cmd.name + "\", \"help\": \"" + cmd.help + "\" }";
        if (i < get_registered_commands().size() - 1)
        {
            json += ",";
        }
        httpd_resp_sendstr_chunk(req, json.c_str());
    }
    httpd_resp_sendstr_chunk(req, "]");

    return httpd_resp_sendstr_chunk(req, NULL);
}

esp_err_t bridge_wildcard_handler(httpd_req_t *req)
{
    // All bridge operations require POST method
    if (req->method != HTTP_POST)
    {
        httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
        return ESP_FAIL;
    }

    // Route bridge operations
    if (strstr(req->uri, "/bridge/reset_wifi"))
    {
        return reset_wifi_handler(req);
    }
    else if (strstr(req->uri, "/bridge/restart"))
    {
        // Handle restart bridge functionality
        httpd_resp_send(req, NULL, 0);
        esp_restart();
        return ESP_OK;
    }

    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Bridge operation not found");
    return ESP_FAIL;
}

esp_err_t mqtt_wildcard_handler(httpd_req_t *req)
{
    // Route MQTT operations
    if (strstr(req->uri, "/mqtt/status") || strstr(req->uri, "/mqtt/config") || strstr(req->uri, "/mqtt/clear"))
    {
        return mqtt_api_handler(req);
    }
    else if (strstr(req->uri, "/mqtt/bridge_status"))
    {
        // All bridge MQTT operations require POST method
        if (req->method != HTTP_POST)
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }
        publish_bridge_info();
        httpd_resp_send(req, NULL, 0);
        return ESP_OK;
    }
    else if (strstr(req->uri, "/mqtt/bridge_discovery"))
    {
        // All bridge MQTT operations require POST method
        if (req->method != HTTP_POST)
        {
            httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
            return ESP_FAIL;
        }
        send_bridge_discovery();
        httpd_resp_send(req, NULL, 0);
        return ESP_OK;
    }

    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "MQTT operation not found");
    return ESP_FAIL;
}

esp_err_t auto_provisioning_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    
    char buf[128];
    snprintf(buf, sizeof(buf), 
             "{ \"enable_provisioning\": %s, \"enable_auto_provisioning\": %s }",
             ble_mesh_get_provisioning_enabled() ? "true" : "false",
             ble_mesh_get_auto_provisioning_enabled() ? "true" : "false");
    
    httpd_resp_send(req, buf, -1);
    return ESP_OK;
}

esp_err_t auto_provisioning_set_handler(httpd_req_t *req)
{
    char buf[256];
    int received = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (received <= 0)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Request body required");
        return ESP_FAIL;
    }
    buf[received] = '\0';
    
    // Parse JSON to get auto_provisioning value
    cJSON *json = cJSON_Parse(buf);
    if (json == NULL)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }
    
    cJSON *auto_prov_item = cJSON_GetObjectItem(json, "enable_auto_provisioning");
    if (cJSON_IsBool(auto_prov_item))
    {
        bool new_value = cJSON_IsTrue(auto_prov_item);
        ble_mesh_set_auto_provisioning_enabled(new_value);
        
        httpd_resp_set_type(req, "application/json");
        snprintf(buf, sizeof(buf), "{ \"success\": true, \"enable_auto_provisioning\": %s }", 
                 new_value ? "true" : "false");
        httpd_resp_send(req, buf, -1);
    }
    else
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing or invalid enable_auto_provisioning field");
        cJSON_Delete(json);
        return ESP_FAIL;
    }
    
    cJSON_Delete(json);
    return ESP_OK;
}

// Shared by all three handlers below: {"group_addr": <first addr, "" if none — legacy
// single-address key some tooling still reads>, "group_addrs": [...], "max": N}.
static void add_group_addrs_to_json(cJSON *root)
{
    uint16_t group_addrs[MESH_MAX_GROUP_ADDRS] = {0};
    uint8_t count = 0;
    mesh_config_load_group_addrs(group_addrs, MESH_MAX_GROUP_ADDRS, &count);

    char hex[8];
    if (count > 0) {
        snprintf(hex, sizeof(hex), "0x%04X", group_addrs[0]);
        cJSON_AddStringToObject(root, "group_addr", hex);
    } else {
        cJSON_AddStringToObject(root, "group_addr", "0x0000");
    }

    cJSON *arr = cJSON_CreateArray();
    for (uint8_t i = 0; i < count; i++) {
        snprintf(hex, sizeof(hex), "0x%04X", group_addrs[i]);
        cJSON_AddItemToArray(arr, cJSON_CreateString(hex));
    }
    cJSON_AddItemToObject(root, "group_addrs", arr);
    cJSON_AddNumberToObject(root, "max", MESH_MAX_GROUP_ADDRS);
}

static void send_group_addrs_json(httpd_req_t *req, bool success)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "success", success);
    add_group_addrs_to_json(root);

    char *json_str = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json_str);
    cJSON_free(json_str);
    cJSON_Delete(root);
}

// Parses {"group_addr": "0xC000" | <number>} from the request body. Returns false (and
// sends the error response itself) if the body is missing/invalid.
static bool parse_group_addr_body(httpd_req_t *req, uint16_t *out_addr)
{
    char buf[128];
    int received = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Request body required");
        return false;
    }
    buf[received] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return false;
    }

    cJSON *addr_item = cJSON_GetObjectItem(json, "group_addr");
    bool ok = false;
    if (cJSON_IsString(addr_item)) {
        char *end = nullptr;
        unsigned long raw = strtoul(addr_item->valuestring, &end, 16);
        if (end != addr_item->valuestring && *end == '\0' && raw > 0 && raw <= 0xFFFF) {
            *out_addr = (uint16_t)raw;
            ok = true;
        }
    } else if (cJSON_IsNumber(addr_item) && addr_item->valuedouble > 0 && addr_item->valuedouble <= 0xFFFF) {
        *out_addr = (uint16_t)addr_item->valuedouble;
        ok = true;
    }
    cJSON_Delete(json);

    if (!ok) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing or invalid group_addr");
    }
    return ok;
}

esp_err_t mesh_settings_get_handler(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    add_group_addrs_to_json(root);

    char *json_str = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json_str);
    cJSON_free(json_str);
    cJSON_Delete(root);
    return ESP_OK;
}

// Adds a group address (up to MESH_MAX_GROUP_ADDRS). Kept as the POST body shape
// existing tooling already uses (esp32-test-provisioner skill, etc.) — was "set the
// one group address", now "add one to the list".
esp_err_t mesh_settings_set_handler(httpd_req_t *req)
{
    uint16_t group_addr = 0;
    if (!parse_group_addr_body(req, &group_addr)) {
        return ESP_FAIL;
    }

    // Same check the stack's own subscribe API applies — reject up front instead of
    // persisting an address it will refuse on every boot.
    if (!ESP_BLE_MESH_ADDR_IS_GROUP(group_addr)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "group_addr must be a group address (0xC000-0xFF00)");
        return ESP_FAIL;
    }

    esp_err_t err = mesh_config_add_group_addr(group_addr);
    if (err == ESP_ERR_NO_MEM) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Already have the maximum number of group addresses");
        return ESP_FAIL;
    }
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to save group address");
        return ESP_FAIL;
    }
    ble_mesh_subscribe_group_addr(group_addr);

    send_group_addrs_json(req, true);
    return ESP_OK;
}

esp_err_t mesh_settings_remove_handler(httpd_req_t *req)
{
    uint16_t group_addr = 0;
    if (!parse_group_addr_body(req, &group_addr)) {
        return ESP_FAIL;
    }

    if (mesh_config_remove_group_addr(group_addr) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to save group addresses");
        return ESP_FAIL;
    }
    ble_mesh_unsubscribe_group_addr(group_addr);

    send_group_addrs_json(req, true);
    return ESP_OK;
}

esp_err_t mesh_keys_get_handler(httpd_req_t *req)
{
    char net_key_hex[33];
    char app_key_hex[33];

    if (!ble_mesh_get_local_keys_hex(net_key_hex, sizeof(net_key_hex), app_key_hex, sizeof(app_key_hex)))
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Mesh keys not available yet");
        return ESP_FAIL;
    }

    mesh_config_t cfg = {};
    mesh_config_load(&cfg);

    char buf[160];
    snprintf(buf, sizeof(buf), "{\"net_key\":\"%s\",\"app_key\":\"%s\",\"mode\":\"%s\"}",
             net_key_hex, app_key_hex, cfg.mode == MESH_MODE_JOIN_EXISTING ? "existing" : "standalone");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, -1);
    return ESP_OK;
}

#ifdef CONFIG_BM2MQTT_DEBUG_TOOLS
// Consolidated mesh state dump for debugging via browser/curl instead of a serial capture.
esp_err_t mesh_debug_status_handler(httpd_req_t *req)
{
    mesh_config_t cfg = {};
    mesh_config_load(&cfg);

    extern struct mesh_network_info_store store;

    char net_key_hex[33] = {0};
    char app_key_hex[33] = {0};
    bool keys_available = ble_mesh_get_local_keys_hex(net_key_hex, sizeof(net_key_hex), app_key_hex, sizeof(app_key_hex));

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "sku",
#ifdef CONFIG_BLE_MESH_PROVISIONER
                             "provisioner"
#else
                             "node_only"
#endif
    );
    cJSON_AddStringToObject(root, "mode", cfg.mode == MESH_MODE_JOIN_EXISTING ? "existing" : "standalone");

    char hex[8];
    snprintf(hex, sizeof(hex), "0x%04X", local_element_addr);
    cJSON_AddStringToObject(root, "local_element_addr", hex);
    snprintf(hex, sizeof(hex), "0x%04X", store.net_idx);
    cJSON_AddStringToObject(root, "net_idx", hex);
    snprintf(hex, sizeof(hex), "0x%04X", store.app_idx);
    cJSON_AddStringToObject(root, "app_idx", hex);
    snprintf(hex, sizeof(hex), "0x%04X", cfg.group_addr_count > 0 ? cfg.group_addrs[0] : 0);
    cJSON_AddStringToObject(root, "group_addr", hex);
    cJSON *group_addrs_arr = cJSON_CreateArray();
    for (uint8_t i = 0; i < cfg.group_addr_count; i++)
    {
        snprintf(hex, sizeof(hex), "0x%04X", cfg.group_addrs[i]);
        cJSON_AddItemToArray(group_addrs_arr, cJSON_CreateString(hex));
    }
    cJSON_AddItemToObject(root, "group_addrs", group_addrs_arr);

    cJSON_AddBoolToObject(root, "local_keys_available", keys_available);
    if (keys_available)
    {
        cJSON_AddStringToObject(root, "net_key", net_key_hex);
        cJSON_AddStringToObject(root, "app_key", app_key_hex);
    }

    cJSON_AddBoolToObject(root, "provisioning_enabled", ble_mesh_get_provisioning_enabled());
    cJSON_AddBoolToObject(root, "auto_provisioning_enabled", ble_mesh_get_auto_provisioning_enabled());

    cJSON *ext_nodes = cJSON_CreateArray();
    int ext_count = 0;
    for_each_external_node([&ext_nodes, &ext_count](const external_mesh_node_t &node)
                            {
        ext_count++;
        cJSON *item = cJSON_CreateObject();
        char addr_hex[8];
        snprintf(addr_hex, sizeof(addr_hex), "0x%04X", node.unicast);
        cJSON_AddStringToObject(item, "addr", addr_hex);
        cJSON_AddNumberToObject(item, "features", node.features);
        if (node.last_seen_us > 0)
        {
            cJSON_AddNumberToObject(item, "last_seen_ms_ago", (double)((esp_timer_get_time() - node.last_seen_us) / 1000));
        }
        else
        {
            cJSON_AddNullToObject(item, "last_seen_ms_ago"); // restored from NVS, not heard from since boot
        }
        cJSON_AddItemToArray(ext_nodes, item); });
    cJSON_AddNumberToObject(root, "external_node_count", ext_count);
    cJSON_AddItemToObject(root, "external_nodes", ext_nodes);

    char *json_str = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json_str);
    cJSON_free(json_str);
    cJSON_Delete(root);
    return ESP_OK;
}
#endif // CONFIG_BM2MQTT_DEBUG_TOOLS

esp_err_t mesh_external_discover_handler(httpd_req_t *req)
{
    esp_err_t err = ble_mesh_discover_external_nodes();
    if (err != ESP_OK)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                             err == ESP_ERR_INVALID_STATE
                                 ? "No group address configured — set one first"
                                 : "Failed to send discovery request");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"discovering\"}");
    return ESP_OK;
}

esp_err_t mesh_external_nodes_get_handler(httpd_req_t *req)
{
    cJSON *arr = cJSON_CreateArray();
    for_each_external_node([&arr](const external_mesh_node_t &node)
                            {
        cJSON *item = cJSON_CreateObject();
        char addr_hex[8];
        snprintf(addr_hex, sizeof(addr_hex), "0x%04X", node.unicast);
        cJSON_AddStringToObject(item, "addr", addr_hex);
        if (node.last_seen_us > 0)
        {
            cJSON_AddNumberToObject(item, "last_seen_ms_ago", (double)((esp_timer_get_time() - node.last_seen_us) / 1000));
        }
        else
        {
            cJSON_AddNullToObject(item, "last_seen_ms_ago"); // restored from NVS, not heard from since boot
        }

        cJSON *features = cJSON_CreateArray();
        if (node.features & FEATURE_GENERIC_ONOFF)
        {
            cJSON_AddItemToArray(features, cJSON_CreateString("onoff"));
            cJSON_AddBoolToObject(item, "onoff", node.onoff != 0);
        }
        if (node.features & FEATURE_GENERIC_LEVEL)
        {
            cJSON_AddItemToArray(features, cJSON_CreateString("level"));
            cJSON_AddNumberToObject(item, "level", node.level);
        }
        if (node.features & FEATURE_LIGHT_LIGHTNESS)
        {
            cJSON_AddItemToArray(features, cJSON_CreateString("lightness"));
        }
        if (node.features & FEATURE_LIGHT_HSL)
        {
            cJSON_AddItemToArray(features, cJSON_CreateString("hsl"));
            cJSON_AddNumberToObject(item, "hue", node.hue);
            cJSON_AddNumberToObject(item, "min_hue", node.min_hue);
            cJSON_AddNumberToObject(item, "max_hue", node.max_hue);
            cJSON_AddNumberToObject(item, "saturation", node.saturation);
            cJSON_AddNumberToObject(item, "min_saturation", node.min_saturation);
            cJSON_AddNumberToObject(item, "max_saturation", node.max_saturation);
        }
        if (node.features & FEATURE_LIGHT_CTL)
        {
            cJSON_AddItemToArray(features, cJSON_CreateString("ctl"));
            cJSON_AddNumberToObject(item, "temperature", node.temperature);
            cJSON_AddNumberToObject(item, "min_temp", node.min_temp);
            cJSON_AddNumberToObject(item, "max_temp", node.max_temp);
        }
        // HSL/CTL Servers extend Light Lightness, so any of the three is dimmable.
        if (node.features & (FEATURE_LIGHT_LIGHTNESS | FEATURE_LIGHT_HSL | FEATURE_LIGHT_CTL))
        {
            cJSON_AddNumberToObject(item, "lightness", node.lightness);
            cJSON_AddNumberToObject(item, "max_lightness", node.max_lightness);
        }
        cJSON_AddItemToObject(item, "features", features);

        cJSON_AddItemToArray(arr, item); });

    char *json_str = cJSON_PrintUnformatted(arr);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json_str);
    cJSON_free(json_str);
    cJSON_Delete(arr);
    return ESP_OK;
}

// "0x0006" or 6 -> 0x0006; false for anything that isn't a single unicast address.
static bool parse_unicast_addr(const cJSON *item, uint16_t *out)
{
    unsigned long raw = 0;
    bool valid = false;
    if (cJSON_IsString(item))
    {
        char *end = nullptr;
        raw = strtoul(item->valuestring, &end, 16);
        valid = end != item->valuestring && *end == '\0';
    }
    else if (cJSON_IsNumber(item))
    {
        valid = item->valuedouble >= 0 && item->valuedouble <= 0xFFFF &&
                item->valuedouble == (double)(unsigned long)item->valuedouble;
        raw = valid ? (unsigned long)item->valuedouble : 0;
    }
    if (!valid || raw > 0xFFFF || !ESP_BLE_MESH_ADDR_IS_UNICAST((uint16_t)raw))
    {
        return false;
    }
    *out = (uint16_t)raw;
    return true;
}

// Dashboard light controls for one External Mesh Node, in Home Assistant's JSON light
// shape ({"addr", "state", "brightness", "color":{"h","s"}, "color_temp"}) — goes
// through the same code as an MQTT command from HA.
esp_err_t mesh_external_light_handler(httpd_req_t *req)
{
    char buf[256];
    int received = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (received <= 0)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Request body required");
        return ESP_FAIL;
    }
    buf[received] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    uint16_t addr = 0;
    if (!parse_unicast_addr(cJSON_GetObjectItem(json, "addr"), &addr))
    {
        cJSON_Delete(json);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "addr must be a valid unicast address (0x0001-0x7FFF)");
        return ESP_FAIL;
    }

    const bool known = external_node_apply_ha_command(addr, json);
    cJSON_Delete(json);
    if (!known)
    {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Unknown external node");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"sent\"}");
    return ESP_OK;
}

esp_err_t mesh_external_command_handler(httpd_req_t *req)
{
    char buf[128];
    int received = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (received <= 0)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Request body required");
        return ESP_FAIL;
    }
    buf[received] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    // Exactly one of onoff / level / lightness selects which model to command.
    cJSON *onoff_item = cJSON_GetObjectItem(json, "onoff");
    cJSON *level_item = cJSON_GetObjectItem(json, "level");
    cJSON *lightness_item = cJSON_GetObjectItem(json, "lightness");
    int field_count = (onoff_item ? 1 : 0) + (level_item ? 1 : 0) + (lightness_item ? 1 : 0);
    // Range-checked: an out-of-range double->int16_t/uint16_t cast is UB, not truncation.
    if (field_count != 1 ||
        (onoff_item && !cJSON_IsBool(onoff_item)) ||
        (level_item && (!cJSON_IsNumber(level_item) || level_item->valuedouble < INT16_MIN || level_item->valuedouble > INT16_MAX)) ||
        (lightness_item && (!cJSON_IsNumber(lightness_item) || lightness_item->valuedouble < 0 || lightness_item->valuedouble > UINT16_MAX)))
    {
        cJSON_Delete(json);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Specify exactly one of: onoff (bool), level (number, -32768..32767), lightness (number, 0..65535)");
        return ESP_FAIL;
    }
    bool onoff = onoff_item && cJSON_IsTrue(onoff_item);
    int16_t level = level_item ? (int16_t)level_item->valuedouble : 0;
    uint16_t lightness = lightness_item ? (uint16_t)lightness_item->valuedouble : 0;

    uint16_t addr = 0;
    cJSON *addr_item = cJSON_GetObjectItem(json, "addr");
    if (addr_item)
    {
        // Explicit target must be a single unicast node — group/broadcast addresses
        // (0xC000-0xFFFF) are only reachable via the configured group address below,
        // never directly from client input, to avoid a request accidentally (or
        // maliciously) commanding every device on the mesh at once. A present-but-
        // malformed addr is an error, never a silent fallback to the group.
        if (!parse_unicast_addr(addr_item, &addr))
        {
            cJSON_Delete(json);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "addr must be a valid unicast address (0x0001-0x7FFF)");
            return ESP_FAIL;
        }
    }
    else
    {
        // No specific address: broadcast to the first configured group address instead.
        uint16_t group_addrs[MESH_MAX_GROUP_ADDRS] = {0};
        uint8_t count = 0;
        mesh_config_load_group_addrs(group_addrs, MESH_MAX_GROUP_ADDRS, &count);
        if (count > 0)
        {
            addr = group_addrs[0];
        }
    }
    cJSON_Delete(json);

    if (addr == 0)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No target address (specify addr or configure a group address)");
        return ESP_FAIL;
    }

    esp_err_t err;
    if (level_item)
    {
        err = ble_mesh_send_external_level_command(addr, level);
    }
    else if (lightness_item)
    {
        err = ble_mesh_send_external_lightness_command(addr, lightness);
    }
    else
    {
        err = ble_mesh_send_external_command(addr, onoff);
    }
    if (err != ESP_OK)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to send command");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"sent\"}");
    return ESP_OK;
}

// Dashboard counterpart of a provisioned node's "MQTT Discovery"/"MQTT Status" buttons.
esp_err_t mesh_external_mqtt_handler(httpd_req_t *req)
{
    char buf[64];
    int received = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (received <= 0)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Request body required");
        return ESP_FAIL;
    }
    buf[received] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    uint16_t addr = 0;
    const bool addr_valid = parse_unicast_addr(cJSON_GetObjectItem(json, "addr"), &addr);
    // Status only (the card's "MQTT Status"), or discovery + status ("MQTT Discovery").
    const bool status_only = cJSON_IsTrue(cJSON_GetObjectItem(json, "status_only"));
    cJSON_Delete(json);

    external_mesh_node_t node;
    if (!addr_valid || !ble_mesh_find_external_node(addr, node))
    {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Unknown external node");
        return ESP_FAIL;
    }
    if (mqtt_credentials().get_connection_state() != mqtt_connection_state_t::CONNECTED)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "MQTT not connected");
        return ESP_FAIL;
    }

    mqtt_notify_external_node_changed(addr, !status_only);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"published\"}");
    return ESP_OK;
}

#ifdef CONFIG_BLE_MESH_NODE
esp_err_t mesh_leave_handler(httpd_req_t *req)
{
    esp_err_t err = ble_mesh_leave_network();
    if (err == ESP_ERR_INVALID_STATE)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Not in a mesh network");
        return ESP_FAIL;
    }
    if (err != ESP_OK)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to leave the mesh network");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"left\"}");
    return ESP_OK;
}
#endif

esp_err_t mesh_external_forget_handler(httpd_req_t *req)
{
    char buf[64];
    int received = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (received <= 0)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Request body required");
        return ESP_FAIL;
    }
    buf[received] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }
    uint16_t addr = 0;
    const bool addr_valid = parse_unicast_addr(cJSON_GetObjectItem(json, "addr"), &addr);
    cJSON_Delete(json);

    external_mesh_node_t removed;
    if (!addr_valid || !ble_mesh_forget_external_node(addr, &removed))
    {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Unknown external node");
        return ESP_FAIL;
    }
    mqtt_forget_external_node(removed);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"forgotten\"}");
    return ESP_OK;
}

#ifdef CONFIG_BM2MQTT_DEBUG_TOOLS
esp_err_t mesh_reset_role_handler(httpd_req_t *req)
{
    // Recovery for a bridge stuck in a Provisioner/Node role mismatch (see ble_mesh_init).
    esp_err_t err = mesh_config_reset_stack_state();
    if (err != ESP_OK)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to reset mesh role state");
        return ESP_FAIL;
    }

    // Also clear our own node identity — mesh_config_reset_stack_state() only wipes mesh_core.
    mesh_config_update([](mesh_config_t *cfg, void *) {
        cfg->node_addr = 0;
        cfg->node_net_idx = 0;
        cfg->node_app_idx = 0xFFFF; // ESP_BLE_MESH_KEY_UNUSED
    }, nullptr);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"reset, restarting\"}");
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_OK;
}

esp_err_t logs_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain");

    if (!websocket_logger_is_history_enabled())
    {
        httpd_resp_sendstr(req, "Log history retention is disabled. Enable it over the debug console with: log_history on\n");
        return ESP_OK;
    }

    // Heap, not stack: LOG_HISTORY_MAX_LINES (200) lines up to ~256 bytes each could
    // reach tens of KB, too large for this task's stack.
    static constexpr size_t BUF_SIZE = 32 * 1024;
    char *buf = (char *)malloc(BUF_SIZE);
    if (!buf)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
        return ESP_FAIL;
    }

    size_t len = websocket_logger_get_history(buf, BUF_SIZE);
    httpd_resp_send(req, buf, len);
    free(buf);
    return ESP_OK;
}
#endif // CONFIG_BM2MQTT_DEBUG_TOOLS

esp_err_t node_wildcard_handler(httpd_req_t *req)
{
    // All node operations require POST method
    if (req->method != HTTP_POST)
    {
        httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
        return ESP_FAIL;
    }

    // Route node operations
    if (strstr(req->uri, "/node/provision"))
    {
        return node_provision_handler(req);
    }
    else if (strstr(req->uri, "/node/unprovision"))
    {
        return node_unprovision_handler(req);
    }
    else if (strstr(req->uri, "/node/set_lightness"))
    {
        return set_lightness_handler(req);
    }
    else if (strstr(req->uri, "/node/set_onoff"))
    {
        return set_onoff_handler(req);
    }
    else if (strstr(req->uri, "/node/nordlux"))
    {
        return nordlux_handler(req);
    }
    else if (strstr(req->uri, "/node/set_hsl"))
    {
        return set_hsl_handler(req);
    }
    else if (strstr(req->uri, "/node/set_temperature"))
    {
        return set_temperature_handler(req);
    }
    else if (strstr(req->uri, "/node/rename"))
    {
        return rename_node_handler(req);
    }
    else if (strstr(req->uri, "/node/send_mqtt_status"))
    {
        return node_send_mqtt_status_handler(req);
    }
    else if (strstr(req->uri, "/node/send_mqtt_discovery"))
    {
        return node_send_mqtt_discovery_handler(req);
    }

    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Node operation not found");
    return ESP_FAIL;
}

esp_err_t reset_wifi_handler(httpd_req_t *req)
{
    LOG_INFO(TAG, "Clearing WiFi credentials via web interface...");

    // Send response first
    httpd_resp_send(req, NULL, 0);

    // Stop WiFi completely first
    esp_wifi_disconnect();
    esp_wifi_stop();

    // Clear WiFi credentials from NVS
    esp_err_t err = wifi_provisioning_clear_credentials();
    if (err == ESP_OK)
    {
        LOG_INFO(TAG, "WiFi credentials cleared successfully");

        // Also clear any WiFi configuration in RAM
        wifi_config_t wifi_config = {};
        esp_wifi_set_config(WIFI_IF_STA, &wifi_config);

        LOG_INFO(TAG, "Restarting device to enter captive portal mode...");
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
    }
    else
    {
        LOG_ERROR(TAG, "Failed to clear WiFi credentials: %s", esp_err_to_name(err));
    }

    return ESP_OK;
}

esp_err_t rename_node_handler(httpd_req_t *req)
{
    LOG_WARN(TAG, "rename_node_handler called");
    char buf[256];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len <= 0 || len >= sizeof(buf))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request size");
        return ESP_FAIL;
    }
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json)
        return httpd_resp_send_500(req);

    const cJSON *name_json = cJSON_GetObjectItemCaseSensitive(json, "name");
    const cJSON *uuid_json = cJSON_GetObjectItemCaseSensitive(json, "uuid");

    if (!name_json || !cJSON_IsString(name_json) || !uuid_json || !cJSON_IsString(uuid_json))
    {
        cJSON_Delete(json);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad request");
        ;
    }

    // Validate name length and content
    const char *name_str = name_json->valuestring;
    if (!name_str || strlen(name_str) == 0 || strlen(name_str) > 31)
    {
        cJSON_Delete(json);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid name length");
    }

    // Validate UUID format
    const char *uuid_str = uuid_json->valuestring;
    if (!uuid_str || strlen(uuid_str) != 32)
    {
        cJSON_Delete(json);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid UUID format");
    }

    uint8_t uuid_tmp[16] = {0};
    for (int i = 0; i < 16; i++)
    {
        if (sscanf(uuid_str + i * 2, "%2hhx", &uuid_tmp[i]) != 1)
        {
            cJSON_Delete(json);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid UUID hex format");
        }
    }

    device_uuid128 uuid{uuid_tmp};

    node_manager().set_node_name(uuid, name_json->valuestring);
    if (auto node = node_manager().get_node(uuid))
    {
        mqtt_send_discovery(node);
    }

    cJSON_Delete(json);
    return httpd_resp_sendstr(req, "OK");
}

// Constants for OTA security
#define OTA_MIN_FIRMWARE_SIZE (32 * 1024)       // 32KB minimum
#define OTA_MAX_FIRMWARE_SIZE (2 * 1024 * 1024) // 2MB maximum
#define OTA_MAX_STORAGE_SIZE (256 * 1024)       // bundle only (dual-slot chips: 224K storage)
// firmware + storage + 16-byte bundle header
#define OTA_MAX_BUNDLE_SIZE (OTA_MAX_FIRMWARE_SIZE + OTA_MAX_STORAGE_SIZE + 64)
#define OTA_BUFFER_SIZE 1024
#define OTA_API_KEY_LENGTH 32  // 32 characters for base64-like encoding
#define OTA_NVS_NAMESPACE "ota_config"
#define OTA_NVS_KEY "api_key"

// Cryptographically secure OTA API key (generated once at first boot)
static char ota_api_key[OTA_API_KEY_LENGTH + 1] = {0};  // +1 for null terminator

// Base64-like character set (URL-safe variant without padding)
static const char base64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

// Generate cryptographically secure random OTA API key
static esp_err_t generate_secure_ota_key()
{
    // Generate random bytes using hardware RNG
    uint8_t random_bytes[24];  // 24 bytes = 32 base64 characters
    esp_fill_random(random_bytes, sizeof(random_bytes));

    // Convert to base64-like string (URL-safe)
    for (int i = 0; i < OTA_API_KEY_LENGTH; i++)
    {
        // Use random bytes to select characters from base64_chars
        int byte_idx = (i * 3) / 4;  // Map 32 chars to 24 bytes
        int bit_offset = ((i * 3) % 4) * 2;
        uint8_t index = (random_bytes[byte_idx] >> bit_offset) & 0x3F;  // 6 bits = 0-63
        ota_api_key[i] = base64_chars[index % 64];
    }
    ota_api_key[OTA_API_KEY_LENGTH] = '\0';

    // Store in NVS for persistence
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(OTA_NVS_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK)
    {
        LOG_ERROR(TAG, "Failed to open NVS for OTA key storage: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_str(nvs_handle, OTA_NVS_KEY, ota_api_key);
    if (err != ESP_OK)
    {
        LOG_ERROR(TAG, "Failed to write OTA key to NVS: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return err;
    }

    err = nvs_commit(nvs_handle);
    nvs_close(nvs_handle);

    if (err == ESP_OK)
    {
        LOG_INFO(TAG, "Generated new cryptographically secure OTA API key");
        LOG_WARN(TAG, "IMPORTANT: Save this OTA key from the web interface - it cannot be recovered!");
    }

    return err;
}

// Load OTA API key from NVS or generate new one if not exists
static esp_err_t load_or_generate_ota_key()
{
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(OTA_NVS_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK)
    {
        LOG_ERROR(TAG, "Failed to open NVS for OTA key: %s", esp_err_to_name(err));
        return err;
    }

    // Try to load existing key
    size_t required_size = sizeof(ota_api_key);
    err = nvs_get_str(nvs_handle, OTA_NVS_KEY, ota_api_key, &required_size);
    nvs_close(nvs_handle);

    if (err == ESP_OK)
    {
        LOG_INFO(TAG, "Loaded existing OTA API key from NVS");
        return ESP_OK;
    }
    else if (err == ESP_ERR_NVS_NOT_FOUND)
    {
        LOG_INFO(TAG, "No existing OTA key found, generating new one...");
        return generate_secure_ota_key();
    }
    else
    {
        LOG_ERROR(TAG, "Failed to read OTA key from NVS: %s", esp_err_to_name(err));
        return err;
    }
}

// Get the OTA API key (for display in web interface)
const char* get_ota_api_key()
{
    if (ota_api_key[0] == '\0')
    {
        load_or_generate_ota_key();
    }
    return ota_api_key;
}

static bool authenticate_ota_request(httpd_req_t *req)
{
    char auth_header[128];
    size_t header_len = httpd_req_get_hdr_value_len(req, "X-OTA-Key");

    if (header_len == 0 || header_len >= sizeof(auth_header))
    {
        LOG_WARN(TAG, "OTA authentication failed: missing or invalid X-OTA-Key header");
        return false;
    }

    if (httpd_req_get_hdr_value_str(req, "X-OTA-Key", auth_header, sizeof(auth_header)) != ESP_OK)
    {
        LOG_WARN(TAG, "OTA authentication failed: could not read X-OTA-Key header");
        return false;
    }

    // Ensure OTA key is loaded/generated
    if (ota_api_key[0] == '\0')
    {
        load_or_generate_ota_key();
    }

    bool authenticated = (strcmp(auth_header, ota_api_key) == 0);
    if (!authenticated)
    {
        LOG_WARN(TAG, "OTA authentication failed: invalid API key");
    }
    else
    {
        LOG_INFO(TAG, "OTA authentication successful");
    }

    return authenticated;
}

esp_err_t validate_ota_request(httpd_req_t *req)
{
    // Validate content length
    if (req->content_len < OTA_MIN_FIRMWARE_SIZE)
    {
        LOG_WARN(TAG, "Firmware too small: %zu bytes (min %d)", req->content_len, OTA_MIN_FIRMWARE_SIZE);
        return ESP_ERR_INVALID_SIZE;
    }

    if (req->content_len > OTA_MAX_FIRMWARE_SIZE)
    {
        LOG_WARN(TAG, "Firmware too large: %zu bytes (max %d)", req->content_len, OTA_MAX_FIRMWARE_SIZE);
        return ESP_ERR_INVALID_SIZE;
    }

    // Log security event
    LOG_WARN(TAG, "OTA upload attempt - Size: %zu bytes", req->content_len);

    return ESP_OK;
}

esp_err_t ota_upload_handler(httpd_req_t *req)
{
    LOG_INFO(TAG, "OTA upload handler called");

    if (req->method != HTTP_POST)
    {
        httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
        return ESP_FAIL;
    }

    // Authenticate request
    if (!authenticate_ota_request(req))
    {
        LOG_WARN(TAG, "Unauthorized OTA upload attempt");
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Authentication required");
        return ESP_FAIL;
    }

    // Refuse before the body is streamed in (issue #44).
    if (!ota_manager::instance().firmware_update_supported())
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, ota_manager::FIRMWARE_OTA_UNSUPPORTED_MSG);
        return ESP_FAIL;
    }

    // Validate request
    esp_err_t validation_err = validate_ota_request(req);
    if (validation_err != ESP_OK)
    {
        if (validation_err == ESP_ERR_INVALID_SIZE)
        {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid firmware size");
        }
        else
        {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request");
        }
        return ESP_FAIL;
    }

    // Get content length
    size_t content_length = req->content_len;

    LOG_INFO(TAG, "Starting OTA upload, content length: %zu bytes", content_length);

    // Begin OTA update
    esp_err_t err = ota_manager_begin(content_length);
    if (err != ESP_OK)
    {
        char error_msg[128];
        snprintf(error_msg, sizeof(error_msg), "Failed to begin OTA: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, error_msg);
        return ESP_FAIL;
    }

    // Read and write firmware data in chunks
    char *buffer = (char *)malloc(OTA_BUFFER_SIZE);
    if (buffer == NULL)
    {
        ota_manager_abort();
        LOG_ERROR(TAG, "Failed to allocate %d bytes for OTA buffer", OTA_BUFFER_SIZE);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory allocation failed");
        return ESP_FAIL;
    }

    esp_err_t ret = ESP_FAIL;
    size_t remaining = content_length;
    size_t total_written = 0;
    int recv_len = 0;

    while (remaining > 0)
    {
        size_t chunk_size = (remaining > OTA_BUFFER_SIZE) ? OTA_BUFFER_SIZE : remaining;
        recv_len = httpd_req_recv(req, buffer, chunk_size);

        if (recv_len <= 0)
        {
            LOG_ERROR(TAG, "OTA receive failed after %zu bytes. Error: %d", total_written, recv_len);
            goto cleanup;
        }

        if ((size_t)recv_len > remaining)
        {
            LOG_ERROR(TAG, "Received more data than expected: %d > %zu", recv_len, remaining);
            goto cleanup;
        }

        err = ota_manager_write((const uint8_t *)buffer, (size_t)recv_len);
        if (err != ESP_OK)
        {
            LOG_ERROR(TAG, "OTA write failed at offset %zu: %s", total_written, esp_err_to_name(err));
            goto cleanup;
        }

        remaining -= (size_t)recv_len;
        total_written += (size_t)recv_len;

        // Log progress every 64KB
        if (total_written % (64 * 1024) == 0)
        {
            LOG_INFO(TAG, "OTA progress: %zu / %zu bytes (%.1f%%)",
                     total_written, content_length,
                     (float)total_written / content_length * 100.0);
        }
    }

    ret = ESP_OK;
    LOG_INFO(TAG, "OTA upload completed: %zu bytes", total_written);

cleanup:
    free(buffer);
    if (ret != ESP_OK)
    {
        ota_manager_abort();
        if (recv_len == HTTPD_SOCK_ERR_TIMEOUT)
        {
            httpd_resp_send_err(req, HTTPD_408_REQ_TIMEOUT, "Upload timeout");
        }
        else
        {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Upload failed");
        }
        return ESP_FAIL;
    }

    // Finalize OTA update
    err = ota_manager_end();
    if (err != ESP_OK)
    {
        char error_msg[300];
        snprintf(error_msg, sizeof(error_msg), "OTA finalization failed: %s", ota_manager::instance().get_last_error());
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, error_msg);
        return ESP_FAIL;
    }

    // Send success response
    httpd_resp_set_type(req, "application/json");
    const char *success_response = "{ \"success\": true, \"message\": \"Firmware uploaded successfully. Device will restart in 3 seconds.\" }";
    httpd_resp_send(req, success_response, -1);

    // Restart after a short delay to allow response to be sent
    vTaskDelay(pdMS_TO_TICKS(3000));
    esp_restart();

    return ESP_OK;
}

esp_err_t storage_upload_handler(httpd_req_t *req)
{
    LOG_INFO(TAG, "Storage upload handler called");

    if (req->method != HTTP_POST)
    {
        httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
        return ESP_FAIL;
    }

    // Authenticate request
    if (!authenticate_ota_request(req))
    {
        LOG_WARN(TAG, "Unauthorized storage upload attempt");
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Authentication required");
        return ESP_FAIL;
    }

    // Get content length
    size_t content_length = req->content_len;

    LOG_INFO(TAG, "Starting storage upload, content length: %zu bytes", content_length);

    // Validate storage file size
    if (content_length < 512)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Storage file too small (minimum 512 bytes)");
        return ESP_FAIL;
    }

    // Upper bound is the storage partition itself (224K dual-slot, 1216K single-slot),
    // checked by ota_manager_begin_storage.
    esp_err_t err = ota_manager_begin_storage(content_length);
    if (err != ESP_OK)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, ota_manager::instance().get_last_error());
        return ESP_FAIL;
    }

    // Read and write storage data in chunks
    char *buffer = (char *)malloc(OTA_BUFFER_SIZE);
    if (buffer == NULL)
    {
        ota_manager_abort();
        LOG_ERROR(TAG, "Failed to allocate %d bytes for storage buffer", OTA_BUFFER_SIZE);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory allocation failed");
        return ESP_FAIL;
    }

    esp_err_t ret = ESP_FAIL;
    size_t remaining = content_length;
    size_t total_written = 0;
    int recv_len = 0;

    while (remaining > 0)
    {
        size_t chunk_size = (remaining > OTA_BUFFER_SIZE) ? OTA_BUFFER_SIZE : remaining;
        recv_len = httpd_req_recv(req, buffer, chunk_size);

        if (recv_len <= 0)
        {
            LOG_ERROR(TAG, "Storage receive failed after %zu bytes. Error: %d", total_written, recv_len);
            goto storage_cleanup;
        }

        if ((size_t)recv_len > remaining)
        {
            LOG_ERROR(TAG, "Received more data than expected: %d > %zu", recv_len, remaining);
            goto storage_cleanup;
        }

        err = ota_manager_write((const uint8_t *)buffer, (size_t)recv_len);
        if (err != ESP_OK)
        {
            LOG_ERROR(TAG, "Storage write failed at offset %zu: %s", total_written, esp_err_to_name(err));
            goto storage_cleanup;
        }

        remaining -= (size_t)recv_len;
        total_written += (size_t)recv_len;

        // Log progress every 32KB
        if (total_written % (32 * 1024) == 0)
        {
            LOG_INFO(TAG, "Storage progress: %zu / %zu bytes (%.1f%%)",
                     total_written, content_length,
                     (float)total_written / content_length * 100.0);
        }
    }

    ret = ESP_OK;
    LOG_INFO(TAG, "Storage upload completed: %zu bytes", total_written);

storage_cleanup:
    free(buffer);
    if (ret != ESP_OK)
    {
        ota_manager_abort();
        if (recv_len == HTTPD_SOCK_ERR_TIMEOUT)
        {
            httpd_resp_send_err(req, HTTPD_408_REQ_TIMEOUT, "Upload timeout");
        }
        else
        {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Upload failed");
        }
        return ESP_FAIL;
    }

    // Finalize storage update
    err = ota_manager_end();
    if (err != ESP_OK)
    {
        char error_msg[128];
        snprintf(error_msg, sizeof(error_msg), "Storage finalization failed: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, error_msg);
        return ESP_FAIL;
    }

    // Send success response
    httpd_resp_set_type(req, "application/json");
    const char *success_response = "{ \"success\": true, \"message\": \"Storage uploaded successfully. Please refresh the page to see changes.\" }";
    httpd_resp_send(req, success_response, -1);

    LOG_INFO(TAG, "Storage update completed successfully");

    return ESP_OK;
}

// ---- Combined firmware + web-interface bundle --------------------------------
//
// Bundle layout (see tools/make_update_bundle.py):
//   offset 0 : 16-byte header
//       char     magic[4]   = "B2MU"
//       uint8_t  version    = 1
//       uint8_t  reserved[3]
//       uint32_t app_size   (little-endian)
//       uint32_t fs_size    (little-endian)
//   offset 16          : app image      (app_size bytes)
//   offset 16+app_size : storage image  (fs_size bytes)
//
// The firmware is written and finalized first (boot partition is switched), then
// the storage image. If the storage phase fails after the firmware succeeded the
// device still boots the new app against the old storage — static_handler serves
// the plain (non-.gz) files that the old image contains, so the dashboard keeps
// working; just re-run the bundle to finish.

struct __attribute__((packed)) ota_bundle_header_t
{
    char magic[4];
    uint8_t version;
    uint8_t reserved[3];
    uint32_t app_size;
    uint32_t fs_size;
};
static_assert(sizeof(ota_bundle_header_t) == 16, "bundle header must be 16 bytes");

static esp_err_t recv_exact(httpd_req_t *req, void *dst, size_t len)
{
    size_t got = 0;
    while (got < len)
    {
        int r = httpd_req_recv(req, static_cast<char *>(dst) + got, len - got);
        if (r <= 0)
            return ESP_FAIL;
        got += static_cast<size_t>(r);
    }
    return ESP_OK;
}

// Stream exactly `len` bytes of the request body through ota_manager_write().
static esp_err_t stream_body_to_ota(httpd_req_t *req, char *buffer, size_t len)
{
    size_t remaining = len;
    while (remaining > 0)
    {
        size_t chunk = (remaining > OTA_BUFFER_SIZE) ? OTA_BUFFER_SIZE : remaining;
        int r = httpd_req_recv(req, buffer, chunk);
        if (r <= 0)
            return ESP_FAIL;
        esp_err_t err = ota_manager_write(reinterpret_cast<const uint8_t *>(buffer), static_cast<size_t>(r));
        if (err != ESP_OK)
            return err;
        remaining -= static_cast<size_t>(r);
    }
    return ESP_OK;
}

esp_err_t ota_bundle_upload_handler(httpd_req_t *req)
{
    LOG_INFO(TAG, "OTA bundle upload handler called");

    if (req->method != HTTP_POST)
    {
        httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
        return ESP_FAIL;
    }

    if (!authenticate_ota_request(req))
    {
        LOG_WARN(TAG, "Unauthorized OTA bundle upload attempt");
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Authentication required");
        return ESP_FAIL;
    }

    // Refuse before the body is streamed in (issue #44).
    if (!ota_manager::instance().firmware_update_supported())
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, ota_manager::FIRMWARE_OTA_UNSUPPORTED_MSG);
        return ESP_FAIL;
    }

    size_t content_length = req->content_len;
    if (content_length < sizeof(ota_bundle_header_t) + OTA_MIN_FIRMWARE_SIZE ||
        content_length > OTA_MAX_BUNDLE_SIZE)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid bundle size");
        return ESP_FAIL;
    }

    ota_bundle_header_t hdr;
    if (recv_exact(req, &hdr, sizeof(hdr)) != ESP_OK)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Failed to read bundle header");
        return ESP_FAIL;
    }

    if (memcmp(hdr.magic, "B2MU", 4) != 0 || hdr.version != 1)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Not a valid update bundle");
        return ESP_FAIL;
    }

    // header fields are little-endian, matching the ESP32
    const size_t app_size = hdr.app_size;
    const size_t fs_size = hdr.fs_size;

    if (sizeof(ota_bundle_header_t) + app_size + fs_size != content_length)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bundle size mismatch");
        return ESP_FAIL;
    }
    if (app_size < OTA_MIN_FIRMWARE_SIZE || app_size > OTA_MAX_FIRMWARE_SIZE)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad firmware size in bundle");
        return ESP_FAIL;
    }
    if (fs_size < 512 || fs_size > OTA_MAX_STORAGE_SIZE)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad storage size in bundle");
        return ESP_FAIL;
    }

    char *buffer = static_cast<char *>(malloc(OTA_BUFFER_SIZE));
    if (buffer == nullptr)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory allocation failed");
        return ESP_FAIL;
    }

    LOG_INFO(TAG, "Bundle: firmware %zu bytes, storage %zu bytes", app_size, fs_size);

    // Phase 1 — firmware
    esp_err_t err = ota_manager_begin(app_size);
    if (err != ESP_OK)
    {
        free(buffer);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to begin firmware update");
        return ESP_FAIL;
    }
    if (stream_body_to_ota(req, buffer, app_size) != ESP_OK)
    {
        ota_manager_abort();
        free(buffer);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Firmware upload failed");
        return ESP_FAIL;
    }
    err = ota_manager_end();
    if (err != ESP_OK)
    {
        free(buffer);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, ota_manager::instance().get_last_error());
        return ESP_FAIL;
    }

    // Phase 2 — web interface (storage)
    err = ota_manager_begin_storage(fs_size);
    if (err != ESP_OK)
    {
        free(buffer);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to begin storage update");
        return ESP_FAIL;
    }
    if (stream_body_to_ota(req, buffer, fs_size) != ESP_OK)
    {
        ota_manager_abort();
        free(buffer);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Storage upload failed");
        return ESP_FAIL;
    }
    err = ota_manager_end();
    free(buffer);
    if (err != ESP_OK)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Storage finalization failed");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{ \"success\": true, \"message\": \"Firmware + web interface updated. Device will restart in 3 seconds.\" }", -1);

    LOG_INFO(TAG, "Bundle update complete, restarting");
    vTaskDelay(pdMS_TO_TICKS(3000));
    esp_restart();

    return ESP_OK;
}

esp_err_t ota_status_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");

    const ota_progress_info_t *progress = ota_manager_get_progress();
    bool in_progress = ota_manager_is_in_progress();
    const char *api_key = get_ota_api_key();

    char response[384];
    snprintf(response, sizeof(response),
             "{ \"in_progress\": %s, \"progress_percent\": %d, \"written_size\": %zu, \"total_size\": %zu, \"status_message\": \"%s\", \"api_key\": \"%s\", \"firmware_ota\": %s }",
             in_progress ? "true" : "false",
             progress->progress_percent,
             progress->written_size,
             progress->total_size,
             progress->status_message ? progress->status_message : "",
             api_key,
             ota_manager::instance().firmware_update_supported() ? "true" : "false");

    httpd_resp_send(req, response, -1);
    return ESP_OK;
}

esp_err_t ota_restart_handler(httpd_req_t *req)
{
    if (req->method != HTTP_POST)
    {
        httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "Method not allowed");
        return ESP_FAIL;
    }

    // Send response first
    httpd_resp_set_type(req, "application/json");
    const char *response = "{ \"success\": true, \"message\": \"Device restarting...\" }";
    httpd_resp_send(req, response, -1);

    // Restart after short delay
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();

    return ESP_OK;
}

httpd_uri_t setup_uri = {
    .uri = "/setup",
    .method = HTTP_GET,
    .handler = setup_handler,
};

esp_err_t root_handler(httpd_req_t *req)
{
    if (wifi_provisioning_get_state() == WIFI_PROV_STATE_AP_STARTED)
    {
        return setup_handler(req);
    }
    // Normal operation - serve index.html from littlefs
    char filepath[640];
    snprintf(filepath, sizeof(filepath), "/littlefs/index.html");

    FILE *file = fopen(filepath, "r");
    if (!file)
    {
        LOG_ERROR(TAG, "Failed to open file: %s", filepath);
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "File not found");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "text/html");
    char chunk[512];
    size_t read_bytes;
    while ((read_bytes = fread(chunk, 1, sizeof(chunk), file)) > 0)
    {
        httpd_resp_send_chunk(req, chunk, read_bytes);
    }
    fclose(file);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

const char *get_content_type(const char *filename)
{
    if (strstr(filename, ".html"))
        return "text/html; charset=UTF-8";
    if (strstr(filename, ".js"))
        return "application/javascript; charset=UTF-8";
    if (strstr(filename, ".css"))
        return "text/css; charset=UTF-8";
    if (strstr(filename, ".png"))
        return "image/png";
    if (strstr(filename, ".ico"))
        return "image/x-icon";
    if (strstr(filename, ".json"))
        return "application/json; charset=UTF-8";
    return "text/plain; charset=UTF-8";
}

esp_err_t setup_handler(httpd_req_t *req)
{
    // Add headers to help with captive portal detection
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache, no-store, must-revalidate");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "Expires", "0");

    // Serve setup.html from filesystem
    const char *filepath = "/littlefs/setup.html";
    FILE *file = fopen(filepath, "r");
    if (!file)
    {
        LOG_ERROR(TAG, "Failed to open setup file: %s", filepath);
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Setup file not found");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "text/html; charset=UTF-8");
    char chunk[512];
    size_t read_bytes;
    while ((read_bytes = fread(chunk, 1, sizeof(chunk), file)) > 0)
    {
        httpd_resp_send_chunk(req, chunk, read_bytes);
    }
    fclose(file);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

// Static file handler for captive portal mode - serves setup page for all non-API requests
esp_err_t static_handler_captive_portal(httpd_req_t *req)
{
    LOG_DEBUG(TAG, "Captive portal static handler: URI=%s", req->uri);

    // Serve setup page for all requests (captive portal redirects everything to setup)
    LOG_INFO(TAG, "Serving setup page in captive portal mode for URI: %s", req->uri);
    return setup_handler(req);
}

// Static file handler for bridge mode - serves files from LittleFS
esp_err_t static_handler(httpd_req_t *req)
{
    LOG_DEBUG(TAG, "Bridge static handler: URI=%s", req->uri);

    char filepath[640];
    if (strcmp(req->uri, "/") == 0)
    {
        snprintf(filepath, sizeof(filepath), "/littlefs/index.html");
    }
    else
    {
        snprintf(filepath, sizeof(filepath), "/littlefs%s", req->uri);
    }

    FILE *file = fopen(filepath, "r");

    // Some assets are stored pre-gzipped (see main/CMakeLists.txt). If the plain
    // file is missing, fall back to "<path>.gz" and serve it with Content-Encoding.
    bool gzipped = false;
    if (!file)
    {
        char gzpath[648];
        snprintf(gzpath, sizeof(gzpath), "%s.gz", filepath);
        file = fopen(gzpath, "r");
        if (file)
            gzipped = true;
    }

    if (!file)
    {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "File not found");
        LOG_DEBUG(TAG, "Failed to open file: %s", filepath);
        return ESP_FAIL;
    }

    const char *content_type = get_content_type(filepath);
    httpd_resp_set_type(req, content_type);
    if (gzipped)
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");

    char chunk[512];
    size_t read_bytes;
    while ((read_bytes = fread(chunk, 1, sizeof(chunk), file)) > 0)
    {
        httpd_resp_send_chunk(req, chunk, read_bytes);
    }
    fclose(file);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

// Static file handlers - separate for captive portal and bridge modes
static httpd_uri_t captive_portal_static_uri = {
    .uri = "/*",
    .method = HTTP_GET,
    .handler = static_handler_captive_portal,
};

static httpd_uri_t bridge_static_uri = {
    .uri = "/*",
    .method = HTTP_GET,
    .handler = static_handler,
};

// Logically grouped bridge handlers array using wildcards
static httpd_uri_t bridge_handlers[] = {
    // Bridge operations handler - /bridge/*
    {
        .uri = "/bridge/*",
        .method = HTTP_POST,
        .handler = bridge_wildcard_handler,
        .user_ctx = NULL},
    // MQTT operations handler - /mqtt/*
    {
        .uri = "/mqtt/*",
        .method = HTTP_GET,
        .handler = mqtt_wildcard_handler,
        .user_ctx = NULL},
    {.uri = "/mqtt/*",
     .method = HTTP_POST,
     .handler = mqtt_wildcard_handler,
     .user_ctx = NULL},
    // Node operations handler - /node/*
    {
        .uri = "/node/*",
        .method = HTTP_POST,
        .handler = node_wildcard_handler,
        .user_ctx = NULL},
    // Remaining API endpoints - /api/*
    {
        .uri = "/api/*",
        .method = HTTP_GET,
        .handler = api_wildcard_handler,
        .user_ctx = NULL},
    {.uri = "/api/*",
     .method = HTTP_POST,
     .handler = api_wildcard_handler,
     .user_ctx = NULL},
    // Specific GET endpoints that remain as-is
    {
        .uri = "/nodes",
        .method = HTTP_GET,
        .handler = nodes_handler,
    },
    {
        .uri = "/nodes.json",
        .method = HTTP_GET,
        .handler = nodes_json_handler,
    },
    {
        .uri = "/",
        .method = HTTP_GET,
        .handler = root_handler,
    }};

static const size_t bridge_handlers_count = sizeof(bridge_handlers) / sizeof(bridge_handlers[0]);

// WiFi provisioning state change callback
static void wifi_state_change_callback(wifi_provisioning_state_t state, void *event_data)
{
    if (!g_server)
    {
        LOG_WARN(TAG, "Web server not initialized, cannot change handlers");
        return;
    }

    LOG_INFO(TAG, "WiFi state changed to: %d", state);

    switch (state)
    {
    case WIFI_PROV_STATE_AP_STARTED:
        LOG_INFO(TAG, "Switching to captive portal mode");
        unregister_bridge_handlers(g_server);
        register_captive_portal_handlers(g_server);
        break;

    case WIFI_PROV_STATE_STA_CONNECTED:
        LOG_INFO(TAG, "Switching to bridge operation mode");
        unregister_captive_portal_handlers(g_server);
        register_bridge_handlers(g_server);
        break;

    case WIFI_PROV_STATE_STA_CONNECTING:
    case WIFI_PROV_STATE_STA_RECONNECTING:
    case WIFI_PROV_STATE_STA_FAILED:
    case WIFI_PROV_STATE_IDLE:
    default:
        // No handler changes needed for these states
        LOG_DEBUG(TAG, "No handler changes needed for state: %d", state);
        break;
    }
}

void start_webserver(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server = NULL;

    config.uri_match_fn = httpd_uri_match_wildcard;
    config.max_uri_handlers = 30;
    config.stack_size = 5120; // Still need 5120 or we can have stack overflow issues when the bridge connects to mqtt, or some other reason ?

    // Improve connection management to prevent file descriptor leaks
    config.max_open_sockets = 4;      // Conservative: 4 client sockets (7 total - 3 internal)
    config.lru_purge_enable = true;   // Enable automatic cleanup of old connections
    config.keep_alive_enable = false; // Disable keep-alive to force connection closure
    config.close_fn = NULL;           // Use default close function
    config.recv_wait_timeout = 3;     // Reduced from 5 - more aggressive cleanup
    config.send_wait_timeout = 3;     // Reduced from 5 - more aggressive cleanup

    if (httpd_start(&server, &config) == ESP_OK)
    {
        wifi_provisioning_state_t current_state = wifi_provisioning_get_state();
        LOG_INFO(TAG, "Starting web server in state: %d", current_state);

        // Register handlers based on current state
        // Each mode (captive portal or bridge) registers its own static file handler
        if (current_state == WIFI_PROV_STATE_AP_STARTED)
        {
            register_captive_portal_handlers(server);
        }
        else
        {
            register_bridge_handlers(server);
        }

        // Store server handle for dynamic registration
        g_server = server;

        // Register callback for WiFi state changes to dynamically switch handlers
        esp_err_t callback_err = wifi_provisioning_set_event_callback(wifi_state_change_callback);
        if (callback_err != ESP_OK)
        {
            LOG_WARN(TAG, "Failed to register WiFi state callback: %s", esp_err_to_name(callback_err));
        }
        else
        {
            LOG_INFO(TAG, "WiFi state change callback registered successfully");
        }

        LOG_INFO(TAG, "Web server started successfully");
    }
    else
    {
        LOG_ERROR(TAG, "Failed to start web server");
    }
}

void register_captive_portal_handlers(httpd_handle_t server)
{
    if (!server)
    {
        LOG_ERROR(TAG, "Server handle is NULL");
        return;
    }

    LOG_INFO(TAG, "Registering captive portal handlers");
    wifi_provisioning_register_captive_portal_handlers(server);
    httpd_register_uri_handler(server, &setup_uri);
    httpd_register_uri_handler(server, &captive_portal_static_uri);
    LOG_INFO(TAG, "Captive portal static file handler registered");
}

namespace
{
      // Array of captive portal URIs that need to be unregistered (matching wifi_provisioning.cpp)
    struct
    {
        const char *uri;
        httpd_method_t method;
    } captive_uris[] = {
        // Android captive portal detection (modern versions)
        {"/generate_204", HTTP_GET},
        {"/gen_204", HTTP_GET},
        {"/ncsi.txt", HTTP_GET},
        {"/connectivity-check.html", HTTP_GET},
        {"/connectivitycheck.gstatic.com/generate_204", HTTP_GET},

        // iOS captive portal detection
        {"/hotspot-detect.html", HTTP_GET},
        {"/library/test/success.html", HTTP_GET},
        {"/captive.apple.com/hotspot-detect.html", HTTP_GET},

        // Windows captive portal detection
        {"/connecttest.txt", HTTP_GET},
        {"/redirect", HTTP_GET},
        {"/msftconnecttest.com/connecttest.txt", HTTP_GET},
        {"/msftncsi.com/ncsi.txt", HTTP_GET},

        // Additional modern connectivity checks
        {"/mobile/status.php", HTTP_GET},
        {"/canonical.html", HTTP_GET},
        {"/success.txt", HTTP_GET},
        {"/kindle-wifi/wifiredirect.html", HTTP_GET},
        {"/kindle-wifi/wifistub.html", HTTP_GET},

        // API endpoints
        {"/api/wifi/scan", HTTP_GET},
        {"/api/wifi/connect", HTTP_POST},
        {"/api/wifi/status", HTTP_GET},
        {"/api/mesh/config", HTTP_POST},
        {"/api/mesh/config", HTTP_GET},
        {"/api/setup/restart", HTTP_POST}};

    constexpr size_t captive_uris_count = sizeof(captive_uris) / sizeof(captive_uris[0]);
}

void unregister_captive_portal_handlers(httpd_handle_t server)
{
    if (!server)
    {
        LOG_ERROR(TAG, "Server handle is NULL");
        return;
    }

    LOG_INFO(TAG, "Unregistering captive portal handlers");

    // Unregister all captive portal handlers
    for (size_t i = 0; i < captive_uris_count; i++)
    {
        esp_err_t err = httpd_unregister_uri_handler(server, captive_uris[i].uri, captive_uris[i].method);
        if (err != ESP_OK && err != ESP_ERR_NOT_FOUND)
        {
            LOG_WARN(TAG, "Failed to unregister captive handler %s: %s",
                     captive_uris[i].uri, esp_err_to_name(err));
        }
    }

    // Unregister setup page
    httpd_unregister_uri_handler(server, "/setup", HTTP_GET);

    // Unregister captive portal static file handler
    httpd_unregister_uri_handler(server, "/*", HTTP_GET);
    LOG_INFO(TAG, "Captive portal static file handler unregistered");
}

void register_bridge_handlers(httpd_handle_t server)
{
    if (!server)
    {
        LOG_ERROR(TAG, "Server handle is NULL");
        return;
    }

    LOG_INFO(TAG, "Registering %zu bridge operation handlers", bridge_handlers_count);

    // Register all bridge handlers from array
    for (size_t i = 0; i < bridge_handlers_count; i++)
    {
        esp_err_t err = httpd_register_uri_handler(server, &bridge_handlers[i]);
        if (err != ESP_OK)
        {
            LOG_WARN(TAG, "Failed to register handler %s: %s",
                     bridge_handlers[i].uri, esp_err_to_name(err));
        }
    }

    // Register websocket logger separately as it's not in the array
    websocket_logger_register_uri(server);
    websocket_logger_install();

    // Register bridge static file handler (must be last - wildcard catch-all)
    httpd_register_uri_handler(server, &bridge_static_uri);
    LOG_INFO(TAG, "Bridge static file handler registered");
}

void unregister_bridge_handlers(httpd_handle_t server)
{
    if (!server)
    {
        LOG_ERROR(TAG, "Server handle is NULL");
        return;
    }

    LOG_INFO(TAG, "Unregistering %zu bridge operation handlers", bridge_handlers_count);

    // Unregister all bridge handlers from array
    for (size_t i = 0; i < bridge_handlers_count; i++)
    {
        esp_err_t err = httpd_unregister_uri_handler(server, bridge_handlers[i].uri, bridge_handlers[i].method);
        if (err != ESP_OK && err != ESP_ERR_NOT_FOUND)
        {
            LOG_WARN(TAG, "Failed to unregister handler %s: %s",
                     bridge_handlers[i].uri, esp_err_to_name(err));
        }
    }

    // Unregister bridge static file handler
    httpd_unregister_uri_handler(server, "/*", HTTP_GET);
    LOG_INFO(TAG, "Bridge static file handler unregistered");

    // Note: websocket_logger handlers are managed separately and don't need manual unregistration
}
