#include "ble_mesh_commands.h"

// Standard C/C++ libraries
#include <esp_console.h>
#include <esp_err.h>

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
#include "nordlux.h"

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

    if (node_is_nordlux(node_info))
    {
        nordlux_send_light(node_info, false);
        return;
    }

    // Values captured now: node_info may change (or be rewritten) before this is sent or retried.
    const uint16_t temperature = node_info->curr_temp;
    const uint16_t lightness = node_info->hsl_l;
    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [temperature, lightness](std::shared_ptr<bm2mqtt_node_info> &node_info)
                                {
                                    LOG_WARN(TAG, "[ble_mesh_ctl_set] Setting CTL for node 0x%04X", node_info->unicast);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_light_client_set_state_t set_state_light = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, ctl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_CTL_SET);

                                    set_state_light.ctl_set.ctl_temperature = temperature;
                                    set_state_light.ctl_set.ctl_lightness = lightness;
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

    if (node_is_nordlux(node_info))
    {
        nordlux_send_light(node_info, false);
        return;
    }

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

void ble_mesh_light_hsl_set(const std::shared_ptr<bm2mqtt_node_info>& node_info, bool colour_changed)
{
    if (!node_info)
        return;

    node_info->color_mode = color_mode_t::hs;

    if (node_is_nordlux(node_info))
    {
        nordlux_send_light(node_info, colour_changed);
        return;
    }

    // In HSL color space, L=0.5 (half of max) is the pure saturated color.
    // Scale HA range [0, max_lightness] → [0, max_lightness/2]; CTL mode gets the full range.
    const uint16_t hue = node_info->hsl_h;
    const uint16_t saturation = node_info->hsl_s;
    const uint16_t lightness = node_info->max_lightness > 0
                                   ? (uint16_t)((uint32_t)node_info->hsl_l * (node_info->max_lightness / 2) / node_info->max_lightness)
                                   : node_info->hsl_l;
    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [hue, saturation, lightness](std::shared_ptr<bm2mqtt_node_info> &node_info)
                                {
                                    LOG_WARN(TAG, "[ble_mesh_light_hsl_set] Setting HSL for node 0x%04X", node_info->unicast);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_light_client_set_state_t set_state = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, hsl_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_HSL_SET);

                                    set_state.hsl_set.hsl_hue = hue;
                                    set_state.hsl_set.hsl_saturation = saturation;
                                    set_state.hsl_set.hsl_lightness = lightness;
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

    if (node_is_nordlux(node_info))
    {
        nordlux_send_onoff(node_info);
        return;
    }

    const bool onoff = node_info->onoff;
    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [onoff](std::shared_ptr<bm2mqtt_node_info> &node_info)
                                {
                                    LOG_WARN(TAG, "[gen_onoff_set] Generic on/off model for node 0x%04X", node_info->unicast);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_generic_client_set_state_t set_state = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, onoff_client.model, ESP_BLE_MESH_MODEL_OP_GEN_ONOFF_SET);
                                    set_state.onoff_set.op_en = false;
                                    set_state.onoff_set.onoff = onoff;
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

    const int16_t level = node_info->level;
    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [level](std::shared_ptr<bm2mqtt_node_info> &node_info)
                                {
                                    LOG_INFO(TAG, "[gen_level_set] Generic Level for node 0x%04X: %d", node_info->unicast, level);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_generic_client_set_state_t set_state = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, level_client.model, ESP_BLE_MESH_MODEL_OP_GEN_LEVEL_SET);
                                    set_state.level_set.op_en = false;
                                    set_state.level_set.level = level;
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

    if (node_is_nordlux(node_info))
    {
        nordlux_send_light(node_info, false);
        return;
    }

    const uint16_t lightness = node_info->hsl_l;
    message_queue().enqueue(node_info,
                            message_payload{
                                .send = [lightness](std::shared_ptr<bm2mqtt_node_info> &node_info)
                                {
                                    LOG_WARN(TAG, "Setting Lightness for node 0x%04X", node_info->unicast);
                                    esp_ble_mesh_client_common_param_t common = {0};
                                    esp_ble_mesh_light_client_set_state_t set_state_light = {0};

                                    node_manager().ble_mesh_set_msg_common(&common, node_info, lightness_cli.model, ESP_BLE_MESH_MODEL_OP_LIGHT_LIGHTNESS_SET);
                                    common.ctx.addr = node_info->unicast;

                                    set_state_light.lightness_set.lightness = lightness;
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

void register_blemesh_action_commands()
{
    /* Register commands */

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