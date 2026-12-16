# nRF52832 固件

目标为 NRF52832-QFAA（512KB Flash / 64KB RAM）裸 IC 自制板。使用 PlatformIO Nordic nRF52 10.12.0 中固定的 Zephyr 2.7.1 工具链，以取得可复现的首轮验证环境。后续量产应单独规划受维护 SDK 的迁移、依赖与安全审查。

`nrf52_dk` 是同芯片的构建起点。`boards/radar.overlay` 对应原型板与 11 月无 COB 卡片的共用三色状态灯和电池采样。独立的 5 V COB Rev A 使用附加覆盖 `boards/radar_cob.overlay`。

## 板级配置

| 功能 | 芯片引脚 | 实现 |
|---|---|---|
| 红灯 LED_R | P0.25 | 低电平点亮；持久化／扫描故障短闪 |
| 绿灯 LED_G | P0.26 | 低电平点亮。标准版与 COB 版保存相遇后亮 300 ms，USB 版正式相遇的后 5 秒常亮 |
| 蓝灯 LED_B | P0.27 | 低电平点亮。配对窗口每 4 秒短闪 25 ms，USB 版正式相遇的前 5 秒每秒闪两次 |
| 电池采样 | P0.04 / AIN2 | 1MΩ＋1MΩ，内部0.6V参考／1⁄6增益，12bit，40µs采样 |
| TXD / RXD | P0.06 / P0.08 | `usb-debug` 使用板载 CH340N；日用镜像关闭 UART |
| RESET / SW1 | P0.21 | `CONFIG_GPIO_AS_PINRESET=y`，不当普通按键读取 |
| 高频／低频时钟 | 32MHz / 32.768kHz | 外部晶振；LF预算暂设50ppm，需按实物晶振全温规格调整 |
| 内部DC/DC | DCC / DEC4外围 | 启用；上电前核对电感与去耦连接 |
| USB-C | 供电；无 COB 卡片另有 CH340N | 固件通过 SWD 烧录，`usb-debug` 启用 UART |
| 5 V COB 使能 | P0.02 | 仅 `card-cob` 镜像配置；默认低电平，记录保存成功后请求 300 ms 高电平，启动间隔至少 1 秒 |
| 无 COB 卡片蜂鸣器 | P0.13 | `usb-debug` 的 PWM0 驱动，默认 4 kHz、12.5% 占空比、100 ms |

电池百分比按 3.3–4.2 V 线性估计。卡片的 WS2812、六个蓝色装饰灯和新增按键单独留给板上验证与交互设计。

## 构建

本工作区已创建独立 `.venv` 工具环境，避免改动系统 Python 依赖。首次配置：

```powershell
cd C:\Users\29088\Desktop\ENT\firmware
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements-dev.txt
```

```powershell
python ..\scripts\generate_protocol.py --check
.\.venv\Scripts\python.exe tools/build.py
.\.venv\Scripts\python.exe tools/build.py --variant card-cob
```

默认 `standard` 镜像位于 `build/nrf52832/zephyr/zephyr.hex`，适用于旧原型和新版无 COB 卡片。只有装配了 5 V COB 开关电路的 Rev A 使用 `build/nrf52832-cob/zephyr/zephyr.hex`。各版本的 `build.log` 在对应构建目录。工程从 Flash 地址 0 启动并使用 Zephyr 蓝牙协议栈。应用和现有引导程序的地址须在烧录前核对。

两版保留相同的 BLE v1 协议、设备编号、配置结构和地址 `0x7A000` 起的 NVS。升级时应先确认目标、保存备份，再仅写应用页。COB 版首先在限流工装上检查 P0.02 低电平、脉冲时间、5 V 带载和温升。

构建脚本使用固定版本的 PlatformIO 工具包，调用 Zephyr 标准 CMake / Ninja 流程，并从 SDK 自带的 `west.yml` 只加载 CMSIS、Nordic HAL、TinyCrypt 三项固定提交。缺少模块时从 Zephyr 官方 GitHub 下载对应提交归档，不修改第三方 SDK 的 manifest。首轮下载安装耗时较长；工具和模块就绪后为增量编译。脚本当前针对 Windows 工具包。

保留的 `platformio.ini` 供 IDE 和烧录工具配置参考。直接 `platformio run` 会尝试安装 SDK 中许多未使用的模块；本轮该完整安装路径因 GitHub 连接失败中断，成功验证的构建入口为 `tools/build.py`。

2026-10-29 用户连接的探针已确认是 ST-LINK/V2；`platformio.ini` 的 IDE 参考设置已改为 `stlink`。实际的只读探测与备份使用 OpenOCD，操作见 [ST-LINK / SWD 联调说明](../docs/STLINK_SWD.md)。配置文件修改不代表已经连通芯片、烧录成功或通过实机测试。

## 无 COB 卡片的 USB 管理与双板调试

对两张带 CH340N 的无 COB 卡片分别通过 SWD 烧录 `build/nrf52832-usb-debug/zephyr/zephyr.hex`。每张卡使用独立的 USB-C 数据线接同一台电脑。UART 使用 115200、8N1，引脚为 P0.06 TX、P0.08 RX。USB-C 供电时，SWD 仅接 DIO、CLK 和 GND。

```powershell
.\.venv\Scripts\python.exe tools/build.py --variant usb-debug
.\.venv\Scripts\python.exe tools/usb_match_test.py ports
.\.venv\Scripts\python.exe tools/usb_match_test.py probe COM7
.\.venv\Scripts\python.exe tools/usb_match_test.py config COM7 | Set-Content -Encoding utf8 profile.json
.\.venv\Scripts\python.exe tools/usb_match_test.py clock COM7
.\.venv\Scripts\python.exe tools/usb_match_test.py configure COM7 profile.json
.\.venv\Scripts\python.exe tools/usb_match_test.py discover COM7 off
.\.venv\Scripts\python.exe tools/usb_match_test.py encounters COM7
.\.venv\Scripts\python.exe tools/usb_match_test.py diagnostics COM7
.\.venv\Scripts\python.exe tools/usb_match_test.py buzzer-config COM7
.\.venv\Scripts\python.exe tools/usb_match_test.py buzzer-config COM7 --frequency 4100 --duration 120 --duty 10
.\.venv\Scripts\python.exe tools/usb_match_test.py buzzer COM7
.\.venv\Scripts\python.exe tools/usb_match_test.py buzzer-stop COM7
.\.venv\Scripts\python.exe tools/usb_match_test.py probe COM7 COM8
.\.venv\Scripts\python.exe tools/usb_match_test.py test COM7 COM8
.\.venv\Scripts\python.exe tools/usb_match_test.py test COM7 COM8 --different-tags
```

换成 Windows 实际显示的端口。`probe` 读取序列号、固件、电量、校时和故障状态。`config` 可导出含 `config` 字段的 JSON，编辑后交给 `configure`，工具以电脑当前时间校时并检查设备确认的版本。`discover COM7 on` 使用已同步且有效的配置。`encounters` 自动分页，并可用 `--after` 从指定游标继续。`diagnostics` 显示当前扫描、广播、存储和测试状态。USB 与蓝牙调用同一套存储和匹配逻辑。

默认测试持续 25 秒，使用 `--seconds` 可设为 5–120 秒。程序核对两张卡的序列号，为每次测试生成两个临时对端令牌，通过两路串口输出各卡收到的广播数、RSSI、相遇记录和绿灯 GPIO 触发次数。匹配组要求双方各有一条对应记录。异标签组要求双方均收到对端广播，且相遇记录和绿灯触发均为零。

`0.1.4-zephyr-usb` 的 `buzzer-config` 可读取或保存 3800–4200 Hz、20–500 ms 和 1%–12.5% 占空比。配置保存到独立的 NVS 条目。用 `buzzer` 试音，用 `buzzer-stop` 提前停止。`--on-match on` 开启同频成功时短鸣，默认为关闭。`diagnostics` 提供蜂鸣器就绪、播放、完成次数和故障状态。双板测试也按蜂鸣器开关核对触发次数。

测试广播携带独立标记。测试记录存于 RAM。测试到时自动结束，并恢复此前的发现状态。日常配置和日常相遇记录沿用原有 NVS。

### 无 COB 卡片的正式相遇提示与第二台客户端

`0.1.6-zephyr-usb` 成功保存一条新的日常相遇后，蓝灯先闪 5 秒，每次亮、灭各 250 ms，共 10 次。随后绿灯常亮 5 秒。整个 10 秒内默认每 500 ms 短鸣 100 ms，共 20 声。声音和灯光均按首次保存的时间安排。提示期间新增其他记录不会让这一轮计时重新开始。若蓝牙传输延迟，错过的节拍会跳过。

本版 USB 固件首次启动或恢复出厂后默认开启相遇蜂鸣，已有独立设置继续生效。通过 `buzzer-config COM7 --on-match off` 保留灯光并静音，改为 `on` 可恢复。`buzzer-stop` 停止当前短鸣并取消本轮后续短鸣。单声时长设为 251–500 ms 时，每秒鸣一次以保留间隔。开机、读取旧记录、同代号去重、存储失败均不会触发 10 秒提示，RAM 调试沿用独立的单次短提示。

USB 命令 `diagnostics` 的 `nearbyReports` 统计本次上电后收到的可解析普通近邻广播，可能来自多个设备。`savedCues` 统计正式保存后启动的提示，`cueActive` 表示提示是否仍在播放。这些计数不能单独证明某个具体对端或实际声光。

USB 版 0.1.7 增加仅删除卡上相遇历史的有线命令 `clearEncounters`。先断开蓝牙，暂停发现和测试，确认没有正在播放的相遇提示。请求中的 `confirmSerial` 必须与当前卡完整编号一致，`cursor` 为最近记录编号的十进制字符串，`limit` 为清理前总条数。任一不符即拒绝。固件把空记录表持久化后再更新内存，保留下一个记录序号、绑定、匹配设置和独立蜂鸣参数。此操作不会删除已同步至手机的副本，也不提供物理介质安全擦除。

USB 版最多记住两个客户端，同时只连接一个。已有一个绑定时重启不会开放第二个名额。先暂停发现、断开当前客户端，确认另一台手机准备好后，从有线 USB 主机发起 60 秒配对。请在受控环境操作，窗口内其他在场设备也可能尝试配对。操作命令中的 COM7 替换为实际串口。

```powershell
.\.venv\Scripts\python.exe tools/usb_match_test.py pairing COM7
.\.venv\Scripts\python.exe tools/usb_match_test.py pairing COM7 open
.\.venv\Scripts\python.exe tools/usb_match_test.py pairing COM7 close
```

第一条只读绑定数量、连接状态、加密状态与额外窗口的剩余时间。第二条开放一次额外配对。配对成功、超时或重启后窗口关闭，第三条可提前结束等待。两台设备一旦绑定均能同步与写入配置，旧的绑定不会自动被替换。标准版与 COB 版仍仅保存一个绑定。

## 核心逻辑测试

测试文件 `tests/test_core.c` 直接运行固件使用的 `radar_core.c`、`wire.c`，不是另一语言重写算法。支持标准 C11 编译器：

```sh
cc -std=c11 -Wall -Wextra -Werror -Iinclude src/radar_core.c src/wire.c tests/test_core.c -o core_tests
./core_tests
```

本轮 Windows 使用虚拟环境中的 Zig 编译 C：

```powershell
.\.venv\Lib\site-packages\ziglang\zig.exe cc -std=c11 -Wall -Wextra -Werror -Iinclude src/radar_core.c src/wire.c tests/test_core.c -o tests/core_tests.exe
.\tests\core_tests.exe
```

## 运行与持久化

固件0.1.2增加稳定的维护编号：加密`status`响应提供 `UR-` 加16位十六进制的`serialNumber`。该值由硬件ID经带固定前缀的SHA-256派生，不写入NVS；重刷和清除配置后仍保持一致。配置／暂停状态的蓝牙名称为 `UR` 加编号末6位，长度8字节，与Flags和128位服务UUID合计31字节。匹配开启时仍发送轮换token，scan response使用通用名称 `UR-Radar`；具体格式与可关联性说明见 [BLE协议](../docs/BLE协议_v1.md)。

1. 上电读取 NVS 配置与64条循环记录；不信任断电前的 Unix 时间，等待手机同步校时。
2. 存储成功加载后，未绑定设备提供 60 秒首次绑定窗口，蓝灯短闪。已有绑定的设备在重启期间也只接受原手机。设置加载失败时，设备保留存储并用红灯提示。GATT 要求加密，采用 Just Works。
3. 手机按 v1 协议写配置，Flash成功后才确认版本；不写入姓名或联系方式。
4. 设备在意向有效期间自行广播、扫描、比较双方规则。每个临时代号独立跟踪，在 5 秒窗口内至少相隔 2 秒的有效观测才尝试记录。收到新配置时重新累计。Flash 保存成功后才提示。
5. 日志分页读取不删除原始记录。Flash满时覆盖最老相遇；NVS负责页管理。
6. 意向到期停止匹配广播与扫描；仍保留原手机配置连接能力。断电重启后需要重新校时。

临时代号每15分钟轮换；相同代号10分钟去重。首版没有跨临时代号的长期身份关联，因此代号轮换后可能再次提醒同一真实人。

详情与实测清单见 `../docs/BLE协议_v1.md`、`../docs/联调与验收.md`。配置、记录与绑定保存在片内Flash；电池寿命、射频、实际延迟、掉电写入和真机权限均需要实测。
