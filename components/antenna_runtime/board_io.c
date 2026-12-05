#include "antenna_host.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "esp_timer.h"

/* The ESP32-S3-DevKitC-1 v1.1 carries one addressable RGB LED on GPIO38. */
static rmt_channel_handle_t channel;
static rmt_encoder_handle_t encoder;
static rmt_symbol_word_t symbols[25];

int antenna_board_init(void)
{
    const gpio_config_t button = {
        .pin_bit_mask = 1ULL << GPIO_NUM_0,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&button);
}

int antenna_button_pressed(void)
{
    return gpio_get_level(GPIO_NUM_0) == 0;
}

uint32_t antenna_uptime_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static int led_init(void)
{
    const rmt_tx_channel_config_t tx = {
        .gpio_num = GPIO_NUM_38, .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 20000000, .mem_block_symbols = 48, .trans_queue_depth = 1,
    };
    const rmt_copy_encoder_config_t copy = {};
    int err = rmt_new_tx_channel(&tx, &channel);
    if (err != ESP_OK) return err;
    err = rmt_new_copy_encoder(&copy, &encoder);
    if (err == ESP_OK) err = rmt_enable(channel);
    if (err != ESP_OK) {
        if (encoder) rmt_del_encoder(encoder);
        rmt_del_channel(channel);
        encoder = NULL;
        channel = NULL;
    }
    return err;
}

int antenna_led_set(uint8_t red, uint8_t green, uint8_t blue)
{
    int err = channel ? ESP_OK : led_init();
    if (err != ESP_OK) return err;
    err = rmt_tx_wait_all_done(channel, 100);
    if (err != ESP_OK) return err;

    const uint8_t grb[] = {green, red, blue};
    size_t index = 0;
    for (size_t color = 0; color < sizeof grb; color++) {
        for (uint8_t bit = 0x80; bit; bit >>= 1) {
            unsigned high = (grb[color] & bit) ? 13 : 7;
            symbols[index++] = (rmt_symbol_word_t){
                .level0 = 1, .duration0 = high, .level1 = 0, .duration1 = 25 - high,
            };
        }
    }
    symbols[index] = (rmt_symbol_word_t){ .duration0 = 3000, .duration1 = 3000 };
    const rmt_transmit_config_t transmit = {0};
    err = rmt_transmit(channel, encoder, symbols, sizeof symbols, &transmit);
    return err == ESP_OK ? rmt_tx_wait_all_done(channel, 100) : err;
}

void antenna_board_release(void)
{
    if (channel) {
        antenna_led_set(0, 0, 0);
        rmt_disable(channel);
        rmt_del_encoder(encoder);
        rmt_del_channel(channel);
        channel = NULL;
        encoder = NULL;
    }
}
