#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config.h"
#include "Display_LGFX.h"
#include "bounce_jar.h"

#include "nj2me/nj.h"
#include "nj2me/nj_port.h"

// Active LCDUI mode tracker (1 = Canvas / Gameplay, 0 = Menu / List / Form)
extern volatile int g_ui_is_canvas;

// Display device instance
LGFX_ST7735 tft;

// Framebuffer allocated in PSRAM: 128 x 128 x 2 bytes (RGB565)
static uint8_t *s_framebuffer = nullptr;

// Event Queue for J2ME Input
static QueueHandle_t s_event_queue = nullptr;

// ST7735 Color Tuning & Swap Profile
static bool s_rgb_order  = true;
static bool s_invert     = false;
static bool s_swap_bytes = true;
static int  s_color_profile = 3; // Permanent default: Profile 3 (RGB Normal + SwapBytes ON - Verified)
static bool s_rotary_reversed = false;

// Movement State for smooth continuous ball rolling
static int s_active_move_key = 0; // 0, NJ_KEY_LEFT, or NJ_KEY_RIGHT
static uint32_t s_move_release_time = 0;

// Rotary Encoder State & Quadrature ISR (proven 16-state Gray code transition machine)
static volatile int s_encoder_delta = 0;
static volatile int8_t s_enc_accum = 0;
static volatile uint8_t s_enc_prev_state = 0x03;

void IRAM_ATTR enc_isr() {
    uint8_t a = digitalRead(PIN_ENC_CLK);
    uint8_t b = digitalRead(PIN_ENC_DT);
    uint8_t curr = (a << 1) | b;
    if (curr == s_enc_prev_state) return;

    uint8_t idx = ((s_enc_prev_state & 0x03) << 2) | curr;
    static const int8_t table[16] = {
        0, -1,  1,  0,
        1,  0,  0, -1,
       -1,  0,  0,  1,
        0,  1, -1,  0
    };
    int8_t val = table[idx];
    if (val != 0) {
        s_enc_accum += val;
        if (curr == 0x03) {
            if (s_enc_accum >= 2) {
                s_encoder_delta += 1;
            } else if (s_enc_accum <= -2) {
                s_encoder_delta -= 1;
            }
            s_enc_accum = 0;
        } else if (s_enc_accum >= 4) {
            s_encoder_delta += 1;
            s_enc_accum = 0;
        } else if (s_enc_accum <= -4) {
            s_encoder_delta -= 1;
            s_enc_accum = 0;
        }
    }
    s_enc_prev_state = curr;
}

// Push a key event pair (Down then Up) into the J2ME event queue
static void push_key_tap(nj_key key) {
    if (!s_event_queue) return;
    nj_event ev_down;
    memset(&ev_down, 0, sizeof(ev_down));
    ev_down.type = NJ_EV_KEY_DOWN;
    ev_down.key = key;
    xQueueSend(s_event_queue, &ev_down, pdMS_TO_TICKS(5));

    nj_event ev_up;
    memset(&ev_up, 0, sizeof(ev_up));
    ev_up.type = NJ_EV_KEY_UP;
    ev_up.key = key;
    xQueueSend(s_event_queue, &ev_up, pdMS_TO_TICKS(5));
}

// Push a single edge event (Key Down or Key Up)
static void push_key_edge(nj_key key, bool down) {
    if (!s_event_queue) return;
    nj_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = down ? NJ_EV_KEY_DOWN : NJ_EV_KEY_UP;
    ev.key = key;
    xQueueSend(s_event_queue, &ev, pdMS_TO_TICKS(5));
}

/* ================================================================= */
/* nano_j2me Port Callbacks                                          */
/* ================================================================= */

static nj_u4 esp_millis(void *ud) {
    (void)ud;
    return (nj_u4)(esp_timer_get_time() / 1000);
}

static void *esp_alloc(void *ud, nj_size n) {
    (void)ud;
    size_t aligned_sz = (n + 15) & ~15;
    void *p = heap_caps_aligned_alloc(16, aligned_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        p = heap_caps_aligned_alloc(16, aligned_sz, MALLOC_CAP_8BIT);
    }
    return p;
}

static void esp_free(void *ud, void *p) {
    (void)ud;
    heap_caps_free(p);
}

static void esp_idle(void *ud) {
    (void)ud;
    vTaskDelay(1);
}

static void esp_sleep_ms(void *ud, nj_u4 ms) {
    (void)ud;
    vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1));
}

static void esp_log_cb(void *ud, int level, const char *msg) {
    (void)ud;
    (void)level;
    Serial.printf("[J2ME] %s\n", msg);
}

static int esp_display_init(void *ud, int *width, int *height, int *stride, void **pixels) {
    (void)ud;
    *width = GAME_W;
    *height = GAME_H;
    *stride = GAME_W * 2;
    *pixels = s_framebuffer;
    return NJ_PIXFMT_RGB565;
}

static void esp_display_present(void *ud, int x, int y, int w, int h) {
    (void)ud;
    if (w <= 0 || h <= 0 || !s_framebuffer) return;

    // Landscape 160x128: game is 128x128 centered at X = 16, Y = 0
    if (w == GAME_W && x == 0) {
        tft.pushImage(GAME_OFFSET_X, GAME_OFFSET_Y + y, GAME_W, h, (uint16_t*)s_framebuffer + y * GAME_W);
    } else {
        for (int r = 0; r < h; r++) {
            tft.pushImage(GAME_OFFSET_X + x, GAME_OFFSET_Y + y + r, w, 1,
                          (uint16_t*)s_framebuffer + (y + r) * GAME_W + x);
        }
    }
}

static int esp_input_poll(void *ud, nj_event *ev) {
    (void)ud;
    if (!s_event_queue) return 0;
    return (xQueueReceive(s_event_queue, ev, 0) == pdTRUE) ? 1 : 0;
}

static int esp_input_push(void *ud, const nj_event *ev) {
    (void)ud;
    if (!s_event_queue || !ev) return 0;
    return (xQueueSend(s_event_queue, ev, 0) == pdTRUE) ? 1 : 0;
}

// RMS Flash Persistence (LittleFS backed)
static int esp_file_open(void *ud, const char *name, const char *mode, nj_file *out) {
    (void)ud;
    char path[128];
    snprintf(path, sizeof(path), "/littlefs/%s.rms", name);
    const char *m = (mode && mode[0]) ? mode : "rb";
    FILE *f = fopen(path, m);
    if (!f) return NJ_ERR;
    out->handle = f;
    fseek(f, 0, SEEK_END);
    out->size = (nj_u4)ftell(f);
    fseek(f, 0, SEEK_SET);
    out->pos = 0;
    return NJ_OK;
}

static nj_s4 esp_file_read(void *ud, nj_file *f, void *buf, nj_u4 n) {
    (void)ud;
    if (!f || !f->handle) return NJ_ERR;
    return (nj_s4)fread(buf, 1, n, (FILE*)f->handle);
}

static nj_s4 esp_file_write(void *ud, nj_file *f, const void *buf, nj_u4 n) {
    (void)ud;
    if (!f || !f->handle) return NJ_ERR;
    return (nj_s4)fwrite(buf, 1, n, (FILE*)f->handle);
}

static int esp_file_seek(void *ud, nj_file *f, nj_u4 pos) {
    (void)ud;
    if (!f || !f->handle) return NJ_ERR;
    return (fseek((FILE*)f->handle, (long)pos, SEEK_SET) == 0) ? NJ_OK : NJ_ERR;
}

static void esp_file_close(void *ud, nj_file *f) {
    (void)ud;
    if (f && f->handle) {
        fclose((FILE*)f->handle);
        f->handle = NULL;
    }
}

static int esp_file_remove(void *ud, const char *name) {
    (void)ud;
    char path[128];
    snprintf(path, sizeof(path), "/littlefs/%s.rms", name);
    return (unlink(path) == 0) ? NJ_OK : NJ_ERR;
}

static int esp_file_exists(void *ud, const char *name) {
    (void)ud;
    char path[128];
    snprintf(path, sizeof(path), "/littlefs/%s.rms", name);
    struct stat st;
    return (stat(path, &st) == 0) ? 1 : 0;
}

/* ================================================================= */
/* ST7735 Color Profile Tuning & RMS Storage                         */
/* ================================================================= */

void apply_color_profile(int profile) {
    s_color_profile = (profile % 8 + 8) % 8;
    s_rgb_order  = (s_color_profile & 1) != 0; // bit 0: false = BGR, true = RGB
    s_swap_bytes = (s_color_profile & 2) != 0; // bit 1: swapBytes
    s_invert     = (s_color_profile & 4) != 0; // bit 2: invertDisplay

    tft.invertDisplay(s_invert);
    tft.setSwapBytes(s_swap_bytes);

    // Directly set MADCTL register on ST7735 controller
    tft.startWrite();
    tft.writeCommand(0x36); // CMD_MADCTL
    uint8_t madctl = 0x20 | 0x40 | 0x04; // Landscape base for ST7735: MAD_MV | MAD_MX | MAD_MH
    if (!s_rgb_order) madctl |= 0x08; // MAD_BGR bit
    tft.writeData(madctl);
    tft.endWrite();

    Serial.printf("[Display] Profile %d: %s %s SwapBytes:%s\n",
                  s_color_profile,
                  s_rgb_order ? "RGB" : "BGR",
                  s_invert ? "INVERTED" : "NORMAL",
                  s_swap_bytes ? "ON" : "OFF");

    if (s_framebuffer) {
        esp_display_present(nullptr, 0, 0, GAME_W, GAME_H);
    }
}

static void save_color_profile(int p) {
    File f = LittleFS.open("/color_prof.bin", "w");
    if (f) {
        f.write((uint8_t)p);
        f.close();
    }
}

static int load_color_profile() {
    File f = LittleFS.open("/color_prof.bin", "r");
    if (f && f.size() >= 1) {
        int p = f.read();
        f.close();
        if (p >= 0 && p < 8) return p;
    }
    return 3; // Default Profile 3: RGB Normal + SwapBytes ON (Verified on ST7735 BlackTab)
}

static void save_rotary_reversed(bool rev) {
    File f = LittleFS.open("/rot_rev.bin", "w");
    if (f) {
        f.write((uint8_t)(rev ? 1 : 0));
        f.close();
    }
}

static bool load_rotary_reversed() {
    File f = LittleFS.open("/rot_rev.bin", "r");
    if (f && f.size() >= 1) {
        int v = f.read();
        f.close();
        return (v == 1);
    }
    return false;
}

/* ================================================================= */
/* Background J2ME VM Task                                           */
/* ================================================================= */
static void j2me_vm_task(void *param) {
    (void)param;
    Serial.println("[ESPounce] Initializing nano_j2me emulator port...");

    nj_port port;
    memset(&port, 0, sizeof(port));
    port.name            = "ESP32-S3 ST7735";
    port.ud              = nullptr;
    port.millis          = esp_millis;
    port.alloc           = esp_alloc;
    port.free            = esp_free;
    port.idle            = esp_idle;
    port.sleep_ms        = esp_sleep_ms;
    port.log             = esp_log_cb;
    port.display_init    = esp_display_init;
    port.display_present = esp_display_present;
    port.input_poll      = esp_input_poll;
    port.input_push      = esp_input_push;
    port.file_open       = esp_file_open;
    port.file_read       = esp_file_read;
    port.file_write      = esp_file_write;
    port.file_seek       = esp_file_seek;
    port.file_close      = esp_file_close;
    port.file_remove     = esp_file_remove;
    port.file_exists     = esp_file_exists;
    port.fps_cap         = 60;

    nj_run_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.jar_data     = _home_mc_ESPounce_data_Bounce_jar;
    opts.jar_size     = _home_mc_ESPounce_data_Bounce_jar_len;
    opts.midlet_class = NULL; // Auto-detect from MANIFEST
    opts.heap_bytes   = 4 * 1024 * 1024; // 4MB in PSRAM

    Serial.printf("[ESPounce] Starting Bounce.jar (size: %u bytes)...\n", opts.jar_size);

    int rc = nj_run(&port, &opts);
    Serial.printf("[ESPounce] MIDlet finished with return code: %d\n", rc);

    vTaskDelete(NULL);
}

/* ================================================================= */
/* Setup & Main Loop                                                 */
/* ================================================================= */
void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 1500);

    Serial.println("\n=================================");
    Serial.println("   ESPounce - Nokia Bounce on    ");
    Serial.println("  ESP32-S3 N16R8 + ST7735 BlackTab");
    Serial.println("=================================");

    Serial.printf("[PSRAM] Total: %u bytes, Free: %u bytes\n", ESP.getPsramSize(), ESP.getFreePsram());
    Serial.printf("[SRAM]  Free: %u bytes\n", ESP.getFreeHeap());

    // 1. Initialize LittleFS for RMS persistence
    if (!LittleFS.begin(true)) {
        Serial.println("[FS] LittleFS mount failed (continuing without persistence)");
    } else {
        Serial.println("[FS] LittleFS mounted successfully");
    }

    // 2. Initialize Hardware Rotary Encoder Pins
    // PIN_ENC_GND (GPIO 3) driven LOW, PIN_ENC_VCC (GPIO 46) driven HIGH 3.3V
    pinMode(PIN_ENC_GND, OUTPUT);
    digitalWrite(PIN_ENC_GND, LOW);

    pinMode(PIN_ENC_VCC, OUTPUT);
    digitalWrite(PIN_ENC_VCC, HIGH);

    pinMode(PIN_ENC_CLK, INPUT_PULLUP);
    pinMode(PIN_ENC_DT, INPUT_PULLUP);
    pinMode(PIN_ENC_SW, INPUT_PULLUP);

    attachInterrupt(digitalPinToInterrupt(PIN_ENC_CLK), enc_isr, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_DT), enc_isr, CHANGE);
    Serial.println("[INPUT] Rotary Encoder initialized with Dual-Edge Quadrature ISR (CLK:11, DT:10, SW:9)");

    s_rotary_reversed = load_rotary_reversed();

    // 3. Initialize Display with LovyanGFX
    tft.init();
    tft.initDMA();
    tft.setRotation(TFT_ROTATION); // 1 = 160x128 Landscape
    tft.setBrightness(255);        // Backlight ON!

    // Apply persistent or default Profile 3 (RGB Normal + SwapBytes ON)
    int initial_profile = load_color_profile();
    apply_color_profile(initial_profile);

    tft.fillScreen(TFT_BLACK);

    // Draw stylish retro Nokia side borders (16px left, 16px right)
    tft.fillRect(0, 0, 16, 128, tft.color565(20, 20, 30));
    tft.fillRect(144, 0, 16, 128, tft.color565(20, 20, 30));

    // 4. Allocate 128x128 Framebuffer in PSRAM
    size_t fb_bytes = GAME_W * GAME_H * 2;
    s_framebuffer = (uint8_t*)heap_caps_aligned_alloc(16, fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_framebuffer) {
        s_framebuffer = (uint8_t*)malloc(fb_bytes);
    }
    if (s_framebuffer) {
        memset(s_framebuffer, 0, fb_bytes);
        Serial.printf("[MEM] Allocated 128x128 framebuffer (%u bytes) in PSRAM\n", fb_bytes);
    } else {
        Serial.println("[ERR] Failed to allocate framebuffer!");
    }

    // 5. Create Event Queue with 64 slots
    s_event_queue = xQueueCreate(64, sizeof(nj_event));

    // 6. Spawn J2ME VM Task on Core 1 with 64KB stack
    xTaskCreatePinnedToCore(
        j2me_vm_task,
        "nj2me_vm",
        64 * 1024,
        NULL,
        5,
        NULL,
        1
    );

    Serial.println("=============================================================");
    Serial.println("Controls:");
    Serial.println("  Twist Knob:       Move Left / Right (continuous smooth roll)");
    Serial.println("  Click Knob:       JUMP (and select menu item)");
    Serial.println("  Long Press (>0.5s): Menu / Pause / Back");
    Serial.println("Display Tuning (Serial commands):");
    Serial.println("  'c' / 'C': Cycle color profile (0 - 7)");
    Serial.println("  'r' / 'R': Toggle RGB <-> BGR");
    Serial.println("  'i' / 'I': Toggle Inverted <-> Normal");
    Serial.println("  's' / 'S': Toggle SwapBytes ON <-> OFF");
    Serial.println("  'd' / 'D': Invert Rotary Direction");
    Serial.println("=============================================================");
}

void loop() {
    uint32_t now = millis();

    // -------------------------------------------------------------
    // 1. Process Serial Tuning Hotkeys
    // -------------------------------------------------------------
    while (Serial.available()) {
        char c = Serial.read();
        if (c == 'c' || c == 'C') {
            apply_color_profile(s_color_profile + 1);
            save_color_profile(s_color_profile);
        } else if (c == 'r' || c == 'R') {
            apply_color_profile(s_color_profile ^ 1);
            save_color_profile(s_color_profile);
        } else if (c == 's' || c == 'S') {
            apply_color_profile(s_color_profile ^ 2);
            save_color_profile(s_color_profile);
        } else if (c == 'i' || c == 'I') {
            apply_color_profile(s_color_profile ^ 4);
            save_color_profile(s_color_profile);
        } else if (c == 'd' || c == 'D') {
            s_rotary_reversed = !s_rotary_reversed;
            save_rotary_reversed(s_rotary_reversed);
            Serial.printf("[INPUT] Rotary direction inverted: %s\n", s_rotary_reversed ? "REVERSED" : "NORMAL");
        }
    }

    // -------------------------------------------------------------
    // 2. Process Rotary Encoder Rotation (Move / Menu Scroll)
    // -------------------------------------------------------------
    int delta = 0;
    noInterrupts();
    delta = s_encoder_delta;
    s_encoder_delta = 0;
    interrupts();

    if (delta != 0) {
        if (s_rotary_reversed) {
            delta = -delta;
        }

        if (g_ui_is_canvas) {
            // --- GAMEPLAY MODE: Rolling the Ball ---
            int target_key = (delta > 0) ? NJ_KEY_RIGHT : NJ_KEY_LEFT;

            if (s_active_move_key != 0 && s_active_move_key != target_key) {
                // Instantly brake/switch direction
                push_key_edge((nj_key)s_active_move_key, false);
                s_active_move_key = 0;
            }

            if (s_active_move_key == 0) {
                s_active_move_key = target_key;
                push_key_edge((nj_key)s_active_move_key, true);
                // Keep key held down for smooth rolling
                s_move_release_time = now + 160 + abs(delta) * 35;
            } else {
                // Continuous rotation keeps the ball rolling at full speed
                s_move_release_time = max(s_move_release_time, now + 140) + abs(delta) * 35;
                if (s_move_release_time > now + 380) {
                    s_move_release_time = now + 380;
                }
            }
        } else {
            // --- MENU MODE: Scrolling Up / Down in List or Form ---
            int steps = abs(delta);
            nj_key dir_key = (delta > 0) ? NJ_KEY_DOWN : NJ_KEY_UP;
            for (int i = 0; i < steps; i++) {
                push_key_tap(dir_key);
            }
        }
    }

    // Check if movement key duration has expired -> release direction
    if (s_active_move_key != 0 && (int32_t)(now - s_move_release_time) >= 0) {
        push_key_edge((nj_key)s_active_move_key, false);
        s_active_move_key = 0;
    }

    // -------------------------------------------------------------
    // 3. Process Rotary Switch (Push-Button Click = Jump / Select)
    //    Short Click: JUMP (GameAction 1 / Canvas.UP + Fire + 5)
    //    Long Press (>500ms): Soft Right / Pause / Menu / Back
    // -------------------------------------------------------------
    int btn_raw = digitalRead(PIN_ENC_SW);
    static int s_last_btn_raw = HIGH;
    static uint32_t s_last_btn_debounce = 0;
    static bool s_debounced_btn_down = false;
    static uint32_t s_btn_press_time = 0;
    static bool s_long_press_fired = false;

    if (btn_raw != s_last_btn_raw) {
        s_last_btn_raw = btn_raw;
        s_last_btn_debounce = now;
    }

    if ((now - s_last_btn_debounce) > 15) {
        bool is_down = (btn_raw == LOW);
        if (is_down != s_debounced_btn_down) {
            s_debounced_btn_down = is_down;
            if (s_debounced_btn_down) {
                // Button Pressed Down
                s_btn_press_time = now;
                s_long_press_fired = false;

                // Send Jump (NJ_KEY_UP is GameAction 1 in BounceCanvas -> JUMP!)
                // Also send Fire and 5 for UI forms, menus, and splash dismiss
                push_key_edge(NJ_KEY_UP, true);
                push_key_edge(NJ_KEY_FIRE, true);
                push_key_edge(NJ_KEY_5, true);
                Serial.println("[INPUT] Rotary Click Pressed -> JUMP / SELECT (KEY_DOWN)");
            } else {
                // Button Released
                if (!s_long_press_fired) {
                    push_key_edge(NJ_KEY_UP, false);
                    push_key_edge(NJ_KEY_FIRE, false);
                    push_key_edge(NJ_KEY_5, false);
                    Serial.println("[INPUT] Rotary Click Released -> (KEY_UP)");
                }
            }
        }
    }

    // Long-press detection (> 500ms) for Menu / Pause (Soft Right)
    if (s_debounced_btn_down && !s_long_press_fired && (now - s_btn_press_time > 500)) {
        s_long_press_fired = true;
        // Release Jump / Select edges
        push_key_edge(NJ_KEY_UP, false);
        push_key_edge(NJ_KEY_FIRE, false);
        push_key_edge(NJ_KEY_5, false);

        // Send Soft Right (Key -7 in BounceCanvas -> Pause / Menu)
        push_key_tap(NJ_KEY_SOFT_RIGHT);
        Serial.println("[INPUT] Rotary Long-Press (>500ms) -> MENU / PAUSE (NJ_KEY_SOFT_RIGHT)");
    }

    vTaskDelay(pdMS_TO_TICKS(10));
}
