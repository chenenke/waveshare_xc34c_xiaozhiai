/* app_user.cpp -- the p4xiao application layer: launcher (Z3) + the Xiaozhi
 * app (Z4) + a canvas demo app for bring-up.
 *
 * The screen is round: everything lives inside the inscribed circle of the
 * 800x800 glass (centre 400,400, R ~ 396). Text is drawn with M5GFX's bundled
 * Chinese efont through an LGFX_Sprite wrapped over the app canvas.
 */
#include <Arduino.h>
#include <SD_MMC.h>
#include <Preferences.h>
#include <lgfx/v1/LGFX_Sprite.hpp>
#include <lgfx/Fonts/efont/lgfx_efont_cn.h>
#include "app.h"
#include "frame_config.h"
#include "board.h"
#include "xiaozhi.h"
#include <string.h>
#include <math.h>

// The Chinese face of the UI: lgfx's u8g2 wrapper over the bundled efont.
static const lgfx::U8g2font s_font24(lgfx_efont_cn_24_b);
static const lgfx::U8g2font s_font16(lgfx_efont_cn_16_b);
static const lgfx::U8g2font s_font14(lgfx_efont_cn_14);

namespace {

constexpr int CX = frame::APP_W / 2, CY = frame::APP_H / 2;   // 400, 400
constexpr int RING_R1 = 352, RING_R2 = 372;

// ---- state --------------------------------------------------------------------
enum AppId { APP_XIAOZHI = 0, APP_DEMO, APP_COUNT };
const char* const k_app_names[APP_COUNT] = { "小智", "画布" };

AppId s_app = APP_XIAOZHI;
bool s_launcher = false;          // the launcher is a mode, not an app
bool s_ptt_down = false;
uint32_t s_t0 = millis();
uint32_t s_frames = 0;
float s_fps = 0;
uint32_t s_last_fps_ms = 0;

// Xiaozhi chat text: written from the session task, read by the render task.
char s_chat[160];
portMUX_TYPE s_chat_mux = portMUX_INITIALIZER_UNLOCKED;
int s_chat_user = 0;              // last line was the user's own words?

// Demo app touch trail.
int s_trail[16][2]; int s_trail_n = 0;

// ---- drawing helpers (RGB565 canvas) --------------------------------------------

inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

void fill_circle(uint16_t* fb, int w, int cx, int cy, int r, uint16_t c) {
  for (int y = cy - r; y <= cy + r; ++y) {
    const int dy = y - cy;
    const int dx = (int)sqrtf((float)(r * r - dy * dy));
    for (int x = cx - dx; x <= cx + dx; ++x)
      if ((unsigned)x < (unsigned)w) fb[y * w + x] = c;
  }
}

// A thick ring arc from a0 to a1 (radians), used for the status ring.
void ring_arc(uint16_t* fb, int w, int cx, int cy, int r1, int r2, float a0, float a1, uint16_t c) {
  const float step = 0.006f;
  for (float a = a0; a < a1; a += step) {
    const float ca = cosf(a), sa = sinf(a);
    for (int r = r1; r <= r2; ++r) {
      const int x = cx + (int)(ca * r), y = cy + (int)(sa * r);
      if ((unsigned)x < (unsigned)w) fb[y * w + x] = c;
    }
  }
}

// Text onto the canvas through a sprite (no extra buffer: it wraps fb).
void text(uint16_t* fb, int w, int h, const char* s, const lgfx::U8g2font* f,
          int x, int y, uint16_t fg, uint16_t bg, bool clear_bg = false) {
  static lgfx::LGFX_Sprite spr;
  spr.setBuffer(fb, w, h, 16);
  spr.setFont(f);
  spr.setTextDatum(lgfx::middle_center);
  if (clear_bg) {
    const int tw = spr.textWidth(s), th = 28;   // generous line box for efont 14-24px
    spr.fillRect(x - tw / 2 - 6, y - th / 2 - 2, tw + 12, th + 4, bg);
  }
  spr.setTextColor(fg, bg);
  spr.drawString(s, x, y);
}

bool in_circle(int x, int y, int cx, int cy, int r) {
  const int dx = x - cx, dy = y - cy;
  return dx * dx + dy * dy <= r * r;
}

// ---- xiaozhi callbacks ------------------------------------------------------------

void xz_on_state(xz_state_t, void*) { /* the render task polls xz_state() */ }

void xz_on_chat(bool from_user, const char* t, void*) {
  portENTER_CRITICAL(&s_chat_mux);
  s_chat_user = from_user;
  strncpy(s_chat, t, sizeof s_chat - 1);
  s_chat[sizeof s_chat - 1] = 0;
  portEXIT_CRITICAL(&s_chat_mux);
}

// ---- the Xiaozhi app (Z4) -----------------------------------------------------------

uint16_t state_color(xz_state_t st) {
  switch (st) {
    case XZ_IDLE:       return rgb565(0, 190, 190);
    case XZ_LISTENING:  return rgb565(60, 255, 60);
    case XZ_THINKING:   return rgb565(255, 170, 0);
    case XZ_SPEAKING:   return rgb565(80, 140, 255);
    case XZ_ACTIVATING: return rgb565(255, 210, 60);
    case XZ_ERROR:      return rgb565(255, 60, 60);
    default:            return rgb565(150, 150, 150);   // off/starting/connecting
  }
}

const char* state_text(xz_state_t st) {
  switch (st) {
    case XZ_OFF:        return "已停止";
    case XZ_STARTING:   return "启动中…";
    case XZ_CONNECTING: return "连接中…";
    case XZ_ACTIVATING: return "等待激活";
    case XZ_IDLE:       return "待命";
    case XZ_LISTENING:  return "聆听中";
    case XZ_THINKING:   return "思考中…";
    case XZ_SPEAKING:   return "回答中";
    case XZ_ERROR:      return "出错了";
  }
  return "?";
}

void render_xiaozhi(uint16_t* fb, int w, int h, uint32_t now) {
  memset(fb, 0, (size_t)w * h * 2);
  const xz_state_t st = xz_state();
  const uint16_t col = state_color(st);
  const float t = (now - s_t0) * 0.001f;

  // Status ring: the round screen IS the state indicator.
  switch (st) {
    case XZ_IDLE: {           // breathing
      const float breathe = 0.5f + 0.5f * sinf(t * 1.6f);
      ring_arc(fb, w, CX, CY, RING_R1 + (int)(8 * (1 - breathe)), RING_R2, 0, 6.2832f, col);
      break;
    }
    case XZ_LISTENING: {      // pulse with speech cadence
      const float pulse = 0.5f + 0.5f * sinf(t * 9.0f);
      ring_arc(fb, w, CX, CY, RING_R1 - (int)(6 * pulse), RING_R2, 0, 6.2832f, col);
      break;
    }
    case XZ_THINKING: {       // sweeping comet
      const float a = t * 4.0f;
      ring_arc(fb, w, CX, CY, RING_R1, RING_R2, a, a + 1.6f, col);
      ring_arc(fb, w, CX, CY, RING_R1, RING_R2, a + 3.1416f, a + 4.7f, col);
      break;
    }
    case XZ_SPEAKING: {       // double counter-rotating arcs
      const float a = -t * 3.0f;
      ring_arc(fb, w, CX, CY, RING_R1, RING_R2 - 6, a, a + 2.4f, col);
      ring_arc(fb, w, CX, CY, RING_R1 + 6, RING_R2, -a, -a + 2.4f, col);
      break;
    }
    default:                  // startup/connect: dashed rotation
      for (int k = 0; k < 8; ++k) {
        const float a = t * 1.2f + k * 0.7854f;
        ring_arc(fb, w, CX, CY, RING_R1, RING_R2, a, a + 0.42f, col);
      }
      break;
  }

  // Centre: state + hint + chat line + volume.
  text(fb, w, h, state_text(st), &s_font24, CX, 300, col, 0);
  const char* hint =
      st == XZ_IDLE ? "说「你好小智」" :
      st == XZ_LISTENING ? "请讲…" :
      st == XZ_CONNECTING || st == XZ_STARTING ? "等待网络…" : "";
  if (hint[0]) text(fb, w, h, hint, &s_font16, CX, 350, rgb565(200, 200, 200), 0);

  if (st == XZ_ACTIVATING) {   // first boot: the one-time code to claim the device
    const char* code = xz_activation_code();
    if (code[0]) {
      text(fb, w, h, code, &s_font24, CX, 368, rgb565(255, 255, 120), 0, true);
      text(fb, w, h, "在 xiaozhi.me 添加设备", &s_font16, CX, 412, rgb565(200, 200, 200), 0);
      text(fb, w, h, "输入上面的激活码", &s_font14, CX, 444, rgb565(160, 160, 160), 0);
    } else {
      text(fb, w, h, "绑定确认中…", &s_font16, CX, 350, rgb565(200, 200, 200), 0);
    }
  }

  char line[168];
  portENTER_CRITICAL(&s_chat_mux);
  const bool has_chat = s_chat[0] != 0;
  const bool user_line = s_chat_user != 0;
  memcpy(line, s_chat, sizeof line);
  portEXIT_CRITICAL(&s_chat_mux);
  if (has_chat)
    text(fb, w, h, line, &s_font14, CX, 420,
         user_line ? rgb565(120, 200, 255) : rgb565(235, 235, 235), 0);

  snprintf(line, sizeof line, "音量 %d", xz_volume());
  text(fb, w, h, line, &s_font14, CX, 465, rgb565(120, 120, 120), 0);

  // PTT button (bottom): press-hold to talk.
  const uint16_t ptt_col = s_ptt_down ? rgb565(60, 255, 60) : rgb565(40, 40, 55);
  fill_circle(fb, w, CX, 610, 78, ptt_col);
  fill_circle(fb, w, CX, 610, 70, s_ptt_down ? rgb565(20, 90, 20) : rgb565(18, 18, 28));
  text(fb, w, h, s_ptt_down ? "松开发送" : "按住说话", &s_font16, CX, 610,
       s_ptt_down ? rgb565(180, 255, 180) : rgb565(170, 170, 190), 0);

  // Side buttons: volume +/- and home (launcher).
  fill_circle(fb, w, 118, CY, 42, rgb565(25, 25, 38));
  fill_circle(fb, w, 682, CY, 42, rgb565(25, 25, 38));
  text(fb, w, h, "－", &s_font16, 118, CY, rgb565(200, 200, 200), 0);
  text(fb, w, h, "＋", &s_font16, 682, CY, rgb565(200, 200, 200), 0);
  fill_circle(fb, w, CX, 108, 38, rgb565(25, 25, 38));
  text(fb, w, h, "应用", &s_font14, CX, 108, rgb565(200, 200, 200), 0);
}

// ---- the demo app (bring-up eye candy + touch proof) ---------------------------------

void render_demo(uint16_t* fb, int w, int h, uint32_t now) {
  memset(fb, 0, (size_t)w * h * 2);
  const float t = (now - s_t0) * 0.001f;
  for (int y = 0; y < h; ++y) {          // subtle radial gradient
    const int dy = y - CY;
    for (int x = 0; x < w; ++x) {
      const int dx = x - CX;
      const int d2 = dx * dx + dy * dy;
      if (d2 > 396 * 396) { fb[y * w + x] = 0x0008; continue; }
      const uint8_t v = (uint8_t)(18 + 26 * (1.0f - sqrtf((float)d2) / 396.0f));
      fb[y * w + x] = rgb565(v / 4, v, v / 3);
    }
  }
  const int r = 150 + (int)(90 * (0.5f + 0.5f * sinf(t * 1.4f)));
  fill_circle(fb, w, CX, CY, r, rgb565(30, 200, 90));
  for (int i = 0; i < s_trail_n; ++i)    // the touch trail
    fill_circle(fb, w, s_trail[i][0], s_trail[i][1], 14, rgb565(255, 140, 0));
  char line[64];
  snprintf(line, sizeof line, "%.1f fps", s_fps);
  text(fb, w, h, "画布", &s_font24, CX, 285, rgb565(255, 255, 255), 0);
  text(fb, w, h, line, &s_font16, CX, 330, rgb565(160, 255, 160), 0);
  text(fb, w, h, "触摸屏幕拖动试试", &s_font14, CX, 370, rgb565(180, 180, 180), 0);
}

// ---- the launcher (Z3) ------------------------------------------------------------------

void render_launcher(uint16_t* fb, int w, int h, uint32_t now) {
  memset(fb, 0, (size_t)w * h * 2);
  (void)now;
  ring_arc(fb, w, CX, CY, RING_R1, RING_R2, 0, 6.2832f, rgb565(70, 70, 110));
  text(fb, w, h, "圆屏应用", &s_font24, CX, 150, rgb565(230, 230, 255), 0);

  // Icons on a circle of their own.
  const int ir = 235, icx = CX, icy = 430;
  for (int i = 0; i < APP_COUNT; ++i) {
    const float a = -1.5708f + (i - (APP_COUNT - 1) * 0.5f) * 1.1f;
    const int x = icx + (int)(cosf(a) * ir), y = icy + (int)(sinf(a) * ir);
    const bool active = (AppId)i == s_app;
    fill_circle(fb, w, x, y, 84, active ? rgb565(40, 90, 60) : rgb565(30, 30, 45));
    // glyph: 小智 = sound waves, 画布 = colour squares
    if (i == APP_XIAOZHI) {
      for (int k = 1; k <= 3; ++k)
        ring_arc(fb, w, x, y, 14 + k * 12, 18 + k * 12, -0.9f, 0.9f, rgb565(120, 255, 200));
      fill_circle(fb, w, x, y, 12, rgb565(120, 255, 200));
    } else {
      for (int k = 0; k < 4; ++k) {
        const int bx = x - 30 + (k % 2) * 32, by = y - 30 + (k / 2) * 32;
        fill_circle(fb, w, bx + 12, by + 12, 13,
                    k == 0 ? rgb565(255, 90, 90) : k == 1 ? rgb565(255, 210, 60) :
                    k == 2 ? rgb565(90, 200, 255) : rgb565(140, 255, 120));
      }
    }
    text(fb, w, h, k_app_names[i], &s_font16, x, y + 112, rgb565(220, 220, 220), 0);
  }
  text(fb, w, h, "点图标启动 · 首次开机默认小智", &s_font14, CX, 640, rgb565(140, 140, 160), 0);
}

int launcher_icon_at(int x, int y) {
  const int ir = 235, icx = CX, icy = 430;
  for (int i = 0; i < APP_COUNT; ++i) {
    const float a = -1.5708f + (i - (APP_COUNT - 1) * 0.5f) * 1.1f;
    const int ix = icx + (int)(cosf(a) * ir), iy = icy + (int)(sinf(a) * ir);
    if (in_circle(x, y, ix, iy, 92)) return i;
  }
  return -1;
}

}  // namespace

// ---- the five shell entry points ---------------------------------------------------------

void app_init() {
  s_t0 = millis();
  Preferences p;
  p.begin("p4xiao", false);
  s_app = (AppId)p.getUChar("defapp", APP_XIAOZHI);
  p.end();
  Serial.printf("[p4xiao] canvas %dx%d round, SD %llu MB, default app: %s\n",
                frame::APP_W, frame::APP_H, SD_MMC.cardSize() >> 20, k_app_names[s_app]);

  static const xz_pins_t pins = {
    .i2c_sda = BOARD_I2C_SDA, .i2c_scl = BOARD_I2C_SCL,
    .i2s_mclk = BOARD_I2S_MCLK, .i2s_sclk = BOARD_I2S_SCLK, .i2s_lrck = BOARD_I2S_LRCK,
    .i2s_dout = BOARD_I2S_DOUT, .i2s_din = BOARD_I2S_DIN,
    .amp_en = BOARD_AMP_EN,
  };
  const xz_callbacks_t cbs = { .on_state = xz_on_state, .on_chat_text = xz_on_chat };
  xz_start(&pins, &cbs);
}

void app_event(const frame::Event& e) {
  if (s_launcher) {
    if (e.kind == frame::Event::POINTER_DOWN) {
      const int id = launcher_icon_at(e.x, e.y);
      if (id >= 0) { s_app = (AppId)id; s_launcher = false; }
    }
    return;
  }
  if (s_app == APP_XIAOZHI) {
    switch (e.kind) {
      case frame::Event::POINTER_DOWN:
        if (in_circle(e.x, e.y, CX, 610, 84)) { s_ptt_down = true; xz_talk_press(); }
        else if (in_circle(e.x, e.y, 118, CY, 46)) xz_set_volume(xz_volume() - 10);
        else if (in_circle(e.x, e.y, 682, CY, 46)) xz_set_volume(xz_volume() + 10);
        else if (in_circle(e.x, e.y, CX, 108, 42)) s_launcher = true;
        break;
      case frame::Event::POINTER_UP:
        if (s_ptt_down) { s_ptt_down = false; xz_talk_release(); }
        break;
      default:
        break;
    }
  } else if (s_app == APP_DEMO && e.kind == frame::Event::POINTER_MOVE) {
    s_trail[s_trail_n % 16][0] = e.x;
    s_trail[s_trail_n % 16][1] = e.y;
    ++s_trail_n;
  }
}

void app_update(uint32_t now_ms) {
  (void)now_ms;
}

void app_render(uint16_t* fb, int w, int h, uint32_t now_ms) {
  ++s_frames;
  if (now_ms - s_last_fps_ms >= 1000) {
    s_fps = s_frames * 1000.0f / (now_ms - s_last_fps_ms);
    s_frames = 0;
    s_last_fps_ms = now_ms;
  }
  if (s_launcher) render_launcher(fb, w, h, now_ms);
  else if (s_app == APP_XIAOZHI) render_xiaozhi(fb, w, h, now_ms);
  else render_demo(fb, w, h, now_ms);
}
