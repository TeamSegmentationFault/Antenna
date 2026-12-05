#include "antenna_host.h"

#define NO_ARGS "{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}"
#define BYTE_FIELD "{\"type\":\"integer\",\"minimum\":0,\"maximum\":255}"
#define OBJ_RESULT "{\"type\":\"object\"}"

static const char capabilities[] =
    "{\"operations\":["
    "{\"name\":\"sample_once\",\"description\":\"Read the physical BOOT button and module state\","
    "\"input_schema\":" NO_ARGS ",\"output_schema\":" OBJ_RESULT "},"
    "{\"name\":\"set_period\",\"description\":\"Set the BOOT telemetry interval in milliseconds\","
    "\"input_schema\":{\"type\":\"object\",\"properties\":{\"period_ms\":{\"type\":\"integer\","
    "\"minimum\":100,\"maximum\":60000}},\"required\":[\"period_ms\"],\"additionalProperties\":false},"
    "\"output_schema\":" OBJ_RESULT "},"
    "{\"name\":\"set_rgb\",\"description\":\"Set the onboard RGB LED\","
    "\"input_schema\":{\"type\":\"object\",\"properties\":{\"red\":" BYTE_FIELD ",\"green\":" BYTE_FIELD
    ",\"blue\":" BYTE_FIELD "},\"required\":[\"red\",\"green\",\"blue\"],\"additionalProperties\":false},"
    "\"output_schema\":" OBJ_RESULT "},"
    "{\"name\":\"echo_blob\",\"description\":\"Return the first binary input unchanged\","
    "\"input_schema\":" NO_ARGS ",\"output_schema\":" OBJ_RESULT "}"
#ifdef ANTENNA_INVERT_COLOR
    ",{\"name\":\"invert_color\",\"description\":\"Invert each channel of the current LED color\","
    "\"input_schema\":" NO_ARGS ",\"output_schema\":" OBJ_RESULT "}"
#endif
    "],\"channels\":[{\"name\":\"board_io\",\"direction\":\"duplex\",\"format\":\"application/octet-stream\","
    "\"max_frame_bytes\":5,\"overflow\":\"drop_oldest\"}]}";

static uint8_t rgb[3];
static uint32_t period_ms = 250;
static uint32_t last_sample, changed_at;
static int channel_open, stable_button, raw_button, pending_event;

static int same_name(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static int color(uint8_t red, uint8_t green, uint8_t blue)
{
    int rc = antenna_led_set(red, green, blue);
    if (!rc) {
        rgb[0] = red;
        rgb[1] = green;
        rgb[2] = blue;
    }
    return rc;
}

static int report(void)
{
    char json[200];
    antenna_snprintf(json, sizeof json,
        "{\"pressed\":%s,\"uptime_ms\":%lu,\"effective_period_ms\":%lu,\"red\":%u,\"green\":%u,\"blue\":%u}",
        antenna_button_pressed() ? "true" : "false", (unsigned long)antenna_uptime_ms(),
        (unsigned long)period_ms, (unsigned)rgb[0], (unsigned)rgb[1], (unsigned)rgb[2]);
    return antenna_return_json(json);
}

static int invoke(const char *name, const antenna_buffer_t *inputs, size_t count)
{
    if (same_name(name, "sample_once")) return report();
    if (same_name(name, "set_period")) {
        int32_t value;
        if (antenna_arg_i32("period_ms", &value) || value < 100 || value > 60000) {
            return antenna_fail("period_ms must be an integer between 100 and 60000");
        }
        period_ms = (uint32_t)value;
        return report();
    }
    if (same_name(name, "set_rgb")) {
        int32_t r, g, b;
        if (antenna_arg_i32("red", &r) || antenna_arg_i32("green", &g) || antenna_arg_i32("blue", &b) ||
            r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) return antenna_fail("Expected RGB bytes");
        if (color((uint8_t)r, (uint8_t)g, (uint8_t)b)) return antenna_fail("RGB output failed");
        return report();
    }
    if (same_name(name, "echo_blob")) {
        if (count != 1) return antenna_fail("Pass exactly one input_id");
        if (antenna_output("application/octet-stream", inputs[0].data, inputs[0].size)) {
            return antenna_fail("Could not copy binary output");
        }
        char json[64];
        antenna_snprintf(json, sizeof json, "{\"size_bytes\":%lu}", (unsigned long)inputs[0].size);
        return antenna_return_json(json);
    }
#ifdef ANTENNA_INVERT_COLOR
    if (same_name(name, "invert_color")) {
        if (color(255 - rgb[0], 255 - rgb[1], 255 - rgb[2])) return antenna_fail("RGB output failed");
        return report();
    }
#endif
    return antenna_fail("Unknown operation");
}

static void tick(uint32_t now)
{
    int pressed = antenna_button_pressed();
    if (pressed != raw_button) {
        raw_button = pressed;
        changed_at = now;
    }
    if (pressed != stable_button && now - changed_at >= 40) {
        stable_button = pressed;
        if (pressed) pending_event = 1;
    }
    if (pending_event && antenna_emit("button_pressed", "{\"pressed\":true}") == 0) pending_event = 0;
    if (channel_open && now - last_sample >= period_ms) {
        uint8_t frame[] = {(uint8_t)(now >> 24), (uint8_t)(now >> 16), (uint8_t)(now >> 8),
                           (uint8_t)now, (uint8_t)stable_button};
        antenna_channel_send("board_io", frame, sizeof frame);
        last_sample = now;
    }
}

static int channel(const char *name, int action, const uint8_t *data, size_t len)
{
    if (!same_name(name, "board_io")) return -1;
    if (action == ANTENNA_CHANNEL_OPEN) {
        channel_open = 1;
        last_sample = antenna_uptime_ms() - period_ms;
        return 0;
    }
    if (action == ANTENNA_CHANNEL_CLOSE) {
        channel_open = 0;
        return 0;
    }
    if (action == ANTENNA_CHANNEL_DATA && channel_open && len == 3) return color(data[0], data[1], data[2]);
    return -1;
}

static int stop(void)
{
    channel_open = 0;
    return 0;
}

int app_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    stable_button = raw_button = antenna_button_pressed();
    const antenna_module_t app = {
        .abi_version = ANTENNA_ABI_VERSION, .struct_size = sizeof(antenna_module_t),
        .manifest_json = capabilities, .invoke = invoke, .tick = tick, .channel = channel, .stop = stop,
    };
    return antenna_register(&app);
}
