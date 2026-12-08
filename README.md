# Waveshare XC34C 小智 AI

> 微雪 **ESP32-P4-WIFI6-Touch-LCD-3.4C**（圆屏 800×800）上的小智 AI 语音固件。
> 基于 `p4frame` 壳层 + `espressif/esp_xiaozhi` 会话内核，开机默认进小智语音对话，点应用图标可切到画布 Demo。

---

## 它是什么

一块 3.4 英寸圆形触摸屏，跑完整的语音对话：

- **开机即小智**：默认进入语音助手，唤醒词「你好小智」，也支持按住屏幕按键对讲（PTT）。
- **圆屏原生适配**：800×800 画布，PPA 零度直拷，没有旋转和留黑边。
- **双麦 + 回采**：ES7210 双麦采集、ES8311 + NS4150 播放，16 kHz opus 上行。
- **WiFi 走协处理器**：板载 ESP32-C6 通过 `esp_wifi_remote` / `esp_hosted` 提供网络。
- **壳层自带工具**：启动器、设置面板、时钟、SD 卡文件管理、Web 界面、USB 键鼠、截图、串口调试台。

底层是 ESP-IDF 6.1.1，`components/xiaozhi` 把 esp_xiaozhi + esp-sr + esp_codec_dev 封装成一组 C 接口，UI 代码只依赖 `xiaozhi.h`，不碰协议细节。

## 硬件

| 项目 | 参数 |
|---|---|
| 主控 | ESP32-P4（16 MB Flash，Hex PSRAM 250 MHz） |
| 屏幕 | 3.4" 圆屏 800×800，JD9365，2-lane MIPI DSI @ 1500 Mbps |
| 触摸 | GT911（I2C，16 位寄存器，地址 0x5D / 0x14 自动探测） |
| 音频 | ES7210 双麦 + ES8311 Codec + NS4150 功放 |
| 网络 | 板载 ESP32-C6（WiFi 协处理器）；板载百兆以太网 PHY（IP101） |
| 其他 | SDMMC、USB Host（键鼠）、LEDC 背光 |

引脚定义在 `main/targets/xc34c.h`，全部对照微雪官方 BSP `waveshare/esp32_p4_wifi6_touch_lcd_xc` 3.0.1 校验过。

## 目录结构

```
.
├── CMakeLists.txt              # 工程配置：板型 xc34c、WiFi 协处理器 c6
├── sdkconfig.defaults          # 公共配置（PSRAM、分区、LVGL、唤醒词等）
├── sdkconfig.defaults.coproc_* # C5 / C6 协处理器片段
├── partitions.csv              # nvs / phy / factory(8MB) / model(srmodels.bin)
├── main/
│   ├── main.cpp                # app_main：NVS 初始化后进入 setup()/loop()
│   ├── app.cpp                 # 壳层：显示任务、串口命令、WiFi、输入
│   ├── app_user.cpp            # 应用层：启动器 + 小智 App + 画布 Demo
│   ├── targets/xc34c.h         # 板型引脚与时序
│   ├── Panel_JD9365.h/.c       # 圆屏初始化表
│   └── ...                     # UI、网络、设置、Web、USB HID 等
├── components/
│   ├── xiaozhi/                # 小智会话封装（本项目核心代码）
│   ├── M5GFX/                  # 图形库（MIT，M5Stack）
│   ├── arduino_compat/         # Arduino API 兼容层
│   ├── ethernet_init/          # 以太网 PHY 初始化
│   └── esp_lcd_jd9366/         # JD9366 面板驱动
├── build.ps1 / flash.ps1       # Windows PowerShell 构建 / 烧录脚本
├── capture_serial.py           # 串口抓日志（120 秒）
└── read_regs.py                # 读 ES7210 寄存器
```

## 构建

需要 ESP-IDF **6.1.x**（项目按 6.1.1 验证）。命令行：

```bash
idf.py set-target esp32p4
idf.py build
```

板型和协处理器在 configure 时选，默认是 `xc34c` + `c6`：

```bash
idf.py -DESP386_TARGET=p4wifi6kit build
idf.py -DESP386_COPROC=c5 build
```

`lv_conf.h` 由 `CMakeLists.txt` 在构建时复制进 `managed_components/lvgl__lvgl/`，保证库和应用看到同一份配置。

**Windows 脚本注意**：`build.ps1` / `flash.ps1` 里有本机的硬编码路径（`C:\Espressif\tools`、`C:\esp\v6.1.1\esp-idf`、`D:\hardware\p4xiao`）。换机器用之前，按自己的安装位置改这几行；`flash.ps1` 还要把串口号换成实际端口。

## 烧录

Flash 16 MB，四个分区。关键偏移（ESP32-P4 的 bootloader 在 `0x2000`，**不是** `0x0`）：

| 偏移 | 内容 |
|---|---|
| `0x2000` | bootloader.bin |
| `0x8000` | partition-table.bin |
| `0x10000` | p4frame.bin（factory，8 MB） |
| `0x810000` | srmodels.bin（esp-sr WakeNet 模型，内存映射） |

用 esptool 烧录：

```bash
python -m esptool --port COM7 --baud 921600 --chip esp32p4 write-flash \
  0x2000  build/bootloader/bootloader.bin \
  0x8000  build/partition_table/partition-table.bin \
  0x10000 build/p4frame.bin \
  0x810000 build/srmodels/srmodels.bin
```

Windows 下可直接 `powershell -NoProfile -ExecutionPolicy Bypass -File flash.ps1 COM7 monitor`。

首次开机小智处于未绑定状态，屏幕会显示一次性激活码，到 [xiaozhi.me](https://xiaozhi.me) 绑定设备。

## 串口命令

波特率 115200。常用命令：

| 命令 | 作用 |
|---|---|
| `S` | 打印运行状态 |
| `F` / `P` | 导出应用画布 / 面板帧缓冲（配合 `tools/shot.py`） |
| `shot` | 截图存到 `/sdcard/screenshots` |
| `type <text>` | 向应用注入文本 |
| `wifi on\|off` / `wifi <ssid> <password>` | 开关 WiFi / 配网 |
| `ip` | 查看 IP |
| `xz` | 查看小智会话状态、激活码、音量 |
| `uplink raw\|afe` | 上行音源切换（原始麦 / AFE 输出） |
| `micgain <db>` | 前级麦克风增益 |
| `esreg [reg [val]]` | 读写 ES7210 寄存器 |
| `diag <mask>` | 启动时跳过指定子系统，用于二分定位 |
| `sdbench` / `i2c <addr> <reg> [val]` | SD 卡测速 / I2C 寄存器读写 |
| `clock tz <POSIX TZ>` | 设置时区 |

## 两个踩过的坑

1. **麦克风通道**：3.4C 的 ES7210 接线与部分工厂固件注释不同，`s0` 读到的是功放回采，真麦在 TDM `slot 1`。判断方法是拿手机在设备旁边放歌：对独立声源有响应的是真麦，只在 TTS 播报时冲高的是回采。
2. **Flash 模式**：PSRAM 250 MHz 本身没问题，配 QIO 会启动失败；`sdkconfig.defaults` 里固定用 DIO。

## 主要依赖

| 组件 | 版本 | 协议 |
|---|---|---|
| `espressif/esp_xiaozhi` | ^0.2 | Apache-2.0 |
| `espressif/esp-sr` | ^2.4 | 见组件声明 |
| `espressif/esp_audio_codec` | ^2.4 | 见组件声明 |
| `espressif/esp_codec_dev` | ~1.5 | 见组件声明 |
| `waveshare/esp32_p4_wifi6_touch_lcd_xc` | 3.0.1 | 见组件声明 |
| `lvgl/lvgl` | ^9 | MIT |
| M5GFX（内置） | 0.3.0 | MIT |
| ESP-IDF | 6.1.x | Apache-2.0 |

完整依赖树与哈希见 `dependencies.lock`。

## 协议

本项目自有代码采用 **MIT License**，详见 [LICENSE](LICENSE)。

内置和拉取的第三方组件（M5GFX、LVGL、esp_xiaozhi、esp-sr、ESP-IDF 等）保留各自原有协议，不因本项目授权而改变。上表列出了已知组件的协议；其余以组件仓库或 `managed_components/` 内的 LICENSE 文件为准。

小智 service（`xiaozhi.me`）是外部服务，使用时遵守其服务条款；本项目不包含服务端代码。
