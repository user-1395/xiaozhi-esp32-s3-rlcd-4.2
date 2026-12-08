#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/lcd_display.h"
#include "system_reset.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "mcp_server.h"
#include "lamp_controller.h"
#include "led/single_led.h"
#include "managers/local_mcp_bridge.h"

#include <esp_log.h>
#include <driver/i2c_master.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <driver/spi_common.h>
#include <vector>

#if defined(LCD_TYPE_ILI9341_SERIAL)
#include "esp_lcd_ili9341.h"
#endif

#if defined(LCD_TYPE_GC9A01_SERIAL)
#include "esp_lcd_gc9a01.h"
static const gc9a01_lcd_init_cmd_t gc9107_lcd_init_cmds[] = {
    //  {cmd, { data }, data_size, delay_ms}
    {0xfe, (uint8_t[]){0x00}, 0, 0},
    {0xef, (uint8_t[]){0x00}, 0, 0},
    {0xb0, (uint8_t[]){0xc0}, 1, 0},
    {0xb1, (uint8_t[]){0x80}, 1, 0},
    {0xb2, (uint8_t[]){0x27}, 1, 0},
    {0xb3, (uint8_t[]){0x13}, 1, 0},
    {0xb6, (uint8_t[]){0x19}, 1, 0},
    {0xb7, (uint8_t[]){0x05}, 1, 0},
    {0xac, (uint8_t[]){0xc8}, 1, 0},
    {0xab, (uint8_t[]){0x0f}, 1, 0},
    {0x3a, (uint8_t[]){0x05}, 1, 0},
    {0xb4, (uint8_t[]){0x04}, 1, 0},
    {0xa8, (uint8_t[]){0x08}, 1, 0},
    {0xb8, (uint8_t[]){0x08}, 1, 0},
    {0xea, (uint8_t[]){0x02}, 1, 0},
    {0xe8, (uint8_t[]){0x2A}, 1, 0},
    {0xe9, (uint8_t[]){0x47}, 1, 0},
    {0xe7, (uint8_t[]){0x5f}, 1, 0},
    {0xc6, (uint8_t[]){0x21}, 1, 0},
    {0xc7, (uint8_t[]){0x15}, 1, 0},
    {0xf0,
    (uint8_t[]){0x1D, 0x38, 0x09, 0x4D, 0x92, 0x2F, 0x35, 0x52, 0x1E, 0x0C,
                0x04, 0x12, 0x14, 0x1f},
    14, 0},
    {0xf1,
    (uint8_t[]){0x16, 0x40, 0x1C, 0x54, 0xA9, 0x2D, 0x2E, 0x56, 0x10, 0x0D,
                0x0C, 0x1A, 0x14, 0x1E},
    14, 0},
    {0xf4, (uint8_t[]){0x00, 0x00, 0xFF}, 3, 0},
    {0xba, (uint8_t[]){0xFF, 0xFF}, 2, 0},
};
#endif
 
#define TAG "CompactWifiBoardLCD"

class CompactWifiBoardLCD : public WifiBoard {
private:
 
    Button boot_button_;
    LcdDisplay* display_;

    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.mosi_io_num = DISPLAY_MOSI_PIN;
        buscfg.miso_io_num = GPIO_NUM_NC;
        buscfg.sclk_io_num = DISPLAY_CLK_PIN;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        buscfg.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeLcdDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;
        // 液晶屏控制IO初始化
        ESP_LOGD(TAG, "Install panel IO");
        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = DISPLAY_CS_PIN;
        io_config.dc_gpio_num = DISPLAY_DC_PIN;
        io_config.spi_mode = DISPLAY_SPI_MODE;
        io_config.pclk_hz = 20 * 1000 * 1000;  // 降到 20MHz：杜邦线/FPC 延长更抗干扰
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_config, &panel_io));

        // 初始化液晶屏驱动芯片
        ESP_LOGD(TAG, "Install LCD driver");
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = DISPLAY_RST_PIN;
        panel_config.rgb_ele_order = DISPLAY_RGB_ORDER;
        panel_config.bits_per_pixel = 16;
#if defined(LCD_TYPE_ILI9341_SERIAL)
        ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(panel_io, &panel_config, &panel));
#elif defined(LCD_TYPE_GC9A01_SERIAL)
        ESP_ERROR_CHECK(esp_lcd_new_panel_gc9a01(panel_io, &panel_config, &panel));
        gc9a01_vendor_config_t gc9107_vendor_config = {
            .init_cmds = gc9107_lcd_init_cmds,
            .init_cmds_size = sizeof(gc9107_lcd_init_cmds) / sizeof(gc9a01_lcd_init_cmd_t),
        };        
#else
        ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(panel_io, &panel_config, &panel));
#endif
        
        esp_lcd_panel_reset(panel);

        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

        // ST7735 128x160  panels are physically 132x162. LVGL only draws the
        // logical 128x160 area, leaving the extra 4 columns / 2 rows unwritten.
        // Their GRAM power-on random value shows as colored noise on the right
        // and bottom edges. Flush the whole physical panel to white once so the
        // unused border is clean. Must run after mirror/swap are configured.
#if defined(CONFIG_LCD_ST7735_128X160)
        {
            const int phys_w = 132;
            const int phys_h = 162;
            std::vector<uint16_t> line(phys_w, 0xFFFF);
            for (int y = 0; y < phys_h; y++) {
                esp_lcd_panel_draw_bitmap(panel, 0, y, phys_w, y + 1, line.data());
            }
            ESP_LOGI(TAG, "ST7735 physical border 132x162 flushed to white");
        }
#endif
#ifdef  LCD_TYPE_GC9A01_SERIAL
        panel_config.vendor_config = &gc9107_vendor_config;
#endif
        display_ = new SpiLcdDisplay(panel_io, panel,
                                    DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
    }

    // 本地 MCP 桥接：云端 LLM 的工具调用经设备 POST 到局域网 PC
    void RegisterLocalMcpTools() {
        auto& mcp_server = McpServer::GetInstance();

        mcp_server.AddTool("self.local.call",
            "Call a tool on the user's local Windows PC to SEARCH THE INTERNET, READ or WRITE files, list files, or check local machine status. "
            "Use when the user asks to GENERATE/SAVE a file ON THE LOCAL COMPUTER / PC / 电脑 / 本地 — including Excel "
            "spreadsheets (表格/Excel), PPT/presentations (PPT/幻灯片/演示文稿), Word documents (Word/文档/报告), "
            "PDF files, notes or text; OR asks to READ / VIEW / OPEN the content of a local file; OR asks about local "
            "disk space / computer status.\n"
            "ALWAYS use this tool for REAL-TIME / ONLINE information: news, weather, prices, sports, stock quotes, "
            "latest events, or anything that needs the current internet — route to web_search. The user's cloud service "
            "has NO general web search; do NOT say you can only search a news database. Use web_search instead.\n"
            "ALSO use this tool for the LOCAL KNOWLEDGE BASE (知识库/RAG/资料库): when the user asks to look up / "
            "search knowledge (查一下知识库/资料里有没有提到XX), or asks to add/remove/list knowledge-base documents. "
            "Route these to kb_search / kb_add / kb_list / kb_remove.\n"
            "Available tools (pass as a JSON object string in `args`):\n"
            "- web_search: {query, max_results?} -> SEARCH THE LIVE INTERNET for real-time info (新闻/天气/价格/最新消息). Use this for any online query!\n"
            "- create_excel: {filename, title, headers:[str], rows:[[str]], sheet_name?}\n"
            "- read_excel: {filename, max_rows?} -> READ an .xlsx into text\n"
            "- create_ppt: {filename, title, slides:[{title, bullets:[str]}]}\n"
            "- read_ppt: {filename, max_slides?}\n"
            "- create_word: {filename, title, paragraphs:[str]}\n"
            "- read_word: {filename, max_paragraphs?}\n"
            "- create_pdf: {filename, title, paragraphs:[str]}\n"
            "- read_pdf: {filename, max_pages?}\n"
            "- write_note: {filename, content}\n"
            "- read_text_file: {filename}\n"
            "- list_generated_files: {}\n"
            "- kb_search: {query, top_k?}\n"
            "- kb_add: {path?}\n"
            "- kb_list: {}\n"
            "- kb_remove: {name}\n"
            "- kb_stats: {}\n"
            "- list_tools: {} -> get the FULL up-to-date tool list\n"
            "- system_status: {}\n"
            "If unsure which tools exist, call tool='list_tools' with args={} first.\n"
            "Args:\n"
            "  tool: one of the tool names above\n"
            "  args: JSON object string with that tool's parameters",
            PropertyList({
                Property("tool", kPropertyTypeString),
                Property("args", kPropertyTypeString)
            }),
            [](const PropertyList& properties) -> ReturnValue {
                auto tool = properties["tool"].value<std::string>();
                auto args = properties["args"].value<std::string>();
                std::string out;
                bool ok = LocalMcpBridge::GetInstance().Call(tool, args, out);
                if (!ok) return std::string("本地工具调用失败：") + out;
                return out;
            });

        mcp_server.AddTool("self.local.set_url",
            "Set the HTTP address of the local PC MCP bridge service. "
            "Use only when the user asks to change the local service address.\n"
            "Args:\n"
            "  url: http URL, e.g. http://192.168.1.11:8124",
            PropertyList({
                Property("url", kPropertyTypeString)
            }),
            [](const PropertyList& properties) -> ReturnValue {
                auto url = properties["url"].value<std::string>();
                if (url.rfind("http://", 0) != 0) {
                    return std::string("地址必须以 http:// 开头");
                }
                LocalMcpBridge::GetInstance().SetUrl(url);
                return std::string("本地服务地址已保存：") + url;
            });
    }

    // 物联网初始化，添加对 AI 可见设备
    void InitializeTools() {
        static LampController lamp(LAMP_GPIO);
        RegisterLocalMcpTools();
    }

public:
    CompactWifiBoardLCD() :
        boot_button_(BOOT_BUTTON_GPIO) {
        InitializeSpi();
        InitializeLcdDisplay();
        InitializeButtons();
        InitializeTools();
        if (DISPLAY_BACKLIGHT_PIN != GPIO_NUM_NC) {
            GetBacklight()->RestoreBrightness();
        }
        
    }

    virtual Led* GetLed() override {
        static SingleLed led(BUILTIN_LED_GPIO);
        return &led;
    }

    virtual AudioCodec* GetAudioCodec() override {
#ifdef AUDIO_I2S_METHOD_SIMPLEX
        static NoAudioCodecSimplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT, AUDIO_I2S_MIC_GPIO_SCK, AUDIO_I2S_MIC_GPIO_WS, AUDIO_I2S_MIC_GPIO_DIN);
#else
        static NoAudioCodecDuplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_GPIO_BCLK, AUDIO_I2S_GPIO_WS, AUDIO_I2S_GPIO_DOUT, AUDIO_I2S_GPIO_DIN);
#endif
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Backlight* GetBacklight() override {
        if (DISPLAY_BACKLIGHT_PIN != GPIO_NUM_NC) {
            static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
            return &backlight;
        }
        return nullptr;
    }
};

DECLARE_BOARD(CompactWifiBoardLCD);
