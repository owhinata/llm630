obj-$(CONFIG_ESP_HOSTED_NG_SDIO) += esp32_sdio.o
esp32_sdio-y := main.o esp_bt.o esp_cmd.o esp_utils.o esp_cfg80211.o esp_stats.o \
		esp_debugfs.o esp_log.o sdio/esp_sdio.o sdio/esp_sdio_api.o
ccflags-y += -I$(src)/include -I$(src) -I$(src)/sdio
CFLAGS_esp_log.o = -DDEBUG
