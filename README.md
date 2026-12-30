# Chain Captain BLE 空中鼠标

在 M5Stack Chain Captain（C160）上运行的 BLE HID 鼠标固件。光标由 BMI270 陀螺仪角速度积分得到；加速度计用于静止判定、重力参考和手腕滚转补偿。电脑端按标准蓝牙鼠标识别，无需自定义驱动。

本目录是独立工程。`build_flash.ps1` **默认只编译**，无需接板。烧录会替换板上的固件和分区表；本工程不修改 `D:\ESP32\ChainCaptainGotchi` 中的文件。

## 硬件

连线全部在主板上，无需外接传感器。

| 项目 | 说明 |
| --- | --- |
| 主控 | ESP32-S3R8，16 MB Flash，8 MB OPI PSRAM |
| 屏幕 | 1.54 寸 240×240 JD9853A |
| IMU | BMI270，I2C SCL=G2，SDA=G3，地址 0x68 |
| 按键 | BtnA=OK/G1，BtnB=PREV/G4，BtnC=NEXT/G5，另有独立电源键 PWR |
| 电源 | M5PM1 + M5IOE1 |
| 无线 | 仅 BLE，无经典蓝牙 |
| USB | 原生 USB Serial/JTAG，VID:PID `303A:1001`，COM 号不固定 |

M5Unified 已在 `getImuData()` 中把 Chain Captain 的 BMI270 轴变换为板级坐标：`X=-Y`，`Y=-X`，`Z=-Z`。本固件直接使用校正后的轴，不再套用 StickS3 变换。

## 握持方向

默认握持：屏幕朝上，机身顶部（板级 +Y）指向前方，像握遥控器一样。

- 水平右转（`-gz`）使光标右移；抬起顶部（`+gx`）使光标上移。
- 手腕滚转时，固件用重力方向补偿。顶部接近竖直或重力参考过弱时，暂时退回机体轴。

这是设计方向，仍需实机握持确认。要反转某个方向，可修改 `air_mouse_logic.h` 中对应的 `kCursorXSign`、`kCursorYSign` 或 `kScrollSign` 后重新编译。

## 按键

屏幕按键名称与 ChainCaptainGotchi 一致：OK 为 BtnA/G1，PREV 为 BtnB/G4，NEXT 为 BtnC/G5。PREV 与 NEXT 的鼠标功能已对调。电源键 PWR 独立于这三个用户键，不参与鼠标单击或拖拽。

| 操作 | 作用 |
| --- | --- |
| OK 短按 | 左键单击 |
| OK 按住约 380 ms | 左键按下，可拖拽；松开结束 |
| NEXT 短按 | 右键单击 |
| NEXT 按住约 320 ms 后俯仰 | 垂直滚轮，抬起向上滚；此时光标不移动 |
| PREV 单击 | 等待双击窗口结束后冻结 / 解除移动和滚轮，按键仍有效 |
| PREV 双击（两次松开间隔不超过 280 ms） | 中键单击 |
| 同时按住 OK+NEXT 约 1 秒 | 重新校准陀螺仪零偏 |
| 同时按住 PREV+NEXT 约 1 秒 | 进入灵敏度调节。NEXT 升高，PREV 降低，OK 保存并退出 |
| 电源键 PWR 双击（两次短按间隔不超过 500 ms） | 屏幕显示 `POWER OFF` 后关机。OK / NEXT / PREV 的双击不会关机 |

关机后保持断电，直到再次单击电源键开机。本固件运行期间，电源键单击由固件识别，以便完成双击关机；长按电源键仍进入下载模式。每次开机都会按当前 PM1 状态重新接管电源键，关机时恢复出厂按键配置。若关机时仍插着 USB，PM1 切断电池供电后主控可能仍由 USB 供电：屏幕保持关闭，再单击电源键会重新启动本固件，之后仍可用电源键双击关机。拔掉 USB 后才会完全断电。

灵敏度共 8 档，默认第 5 档，断电后保留。屏幕显示 `S5` 这类档位。调节时指针暂停。

上电后保持静止，直到显示 `CAL OK`。每次采样约 1 秒，最多尝试 4 次。如果显示 `CAL FAILED Hold OK+NEXT`，移动和滚轮将暂停，HID 就绪后仍可单击。把设备放稳，同时按住 OK+NEXT 约 1 秒重试。即使提前松开，组合键也会抑制 OK、NEXT 的单键操作，直到两键全部松开。

## 仅编译（默认）

在 PowerShell 中运行：

```powershell
Set-Location D:\ESP32\ChainCaptainAirMouse
.\build_flash.ps1
```

脚本不查找端口、不上传、不复位。**只使用本次成功编译的产物，不要取工程下旧 `build` 目录的镜像。** 默认输出在 Windows 临时目录，后续编译可能覆盖：

| PowerShell 路径 | 内容 |
| --- | --- |
| `$env:TEMP\ChainCaptainAirMouse-build\ChainCaptainAirMouse.ino.bin` | 应用镜像，对应本分区表的 `app0`（`0x10000`），不能当作整片镜像 |
| `$env:TEMP\ChainCaptainAirMouse-build\ChainCaptainAirMouse.ino.merged.bin` | 从地址 0 起的 16 MB 合并镜像，含引导程序、分区表、`boot_app0` 和应用；填充区可能覆盖 NVS 等数据，不用于常规升级 |

本机使用 Arduino CLI 1.6.0、M5Stack ESP32 3.3.10、M5Unified 0.3.2 和 M5GFX 0.3.2。等价的手动编译命令：

```powershell
$cli = "D:\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
$fqbn = "m5stack:esp32:m5stack_chain_captain:PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc,PartitionScheme=default_8MB,UploadSpeed=921600,EraseFlash=none"
& $cli compile --fqbn $fqbn --build-property build.flash_size=16MB --build-path "$env:TEMP\ChainCaptainAirMouse-build" D:\ESP32\ChainCaptainAirMouse
```

该板没有 FlashMode / FlashFreq / FlashSize 菜单。板级 `boot=qio`，生成的 `flash_args` 为 `dio`、80 MHz、16 MB。必须选择 OPI PSRAM；`build.flash_size=16MB` 覆盖默认的 4 MB。`default_8MB` 是分区布局，单个应用槽上限 3,342,336 字节，不表示芯片只有 8 MB。`--build-property` 只用于编译，不能传给本机 CLI 的 `upload`。

## 离线回归测试

两组测试均不接板。Arduino 编译固件时不会自动执行它们。

**按键、移动和校准**：在 Visual Studio 的 **x64 Native Tools Command Prompt**（`cmd.exe`，不是 PowerShell）中执行。测试含组合键、连接切换、按键释放重试、单击时序、运动方向及校准判定。不要定义 `NDEBUG`，否则 `assert` 将失效。

```bat
cd /d D:\ESP32\ChainCaptainAirMouse
cl /nologo /std:c++17 /W4 /WX /EHsc tests\air_mouse_logic_test.cpp /Fo"%TEMP%\air_mouse_logic_test.obj" /Fe"%TEMP%\air_mouse_logic_test.exe" && "%TEMP%\air_mouse_logic_test.exe"
```

**BLE HID 编译期断言**：在 PowerShell 中执行。脚本使用本机 M5Stack 3.3.10 的 ESP32-S3 工具链，以 `-fsyntax-only` 检查报告布局、加密和订阅顺序、认证超时及重连状态；不模拟真实蓝牙通信。

```powershell
Set-Location D:\ESP32\ChainCaptainAirMouse
.\tests\test_ble_hid_mouse.ps1
```

两项分别应输出 `PASS:` 和 `BLE HID compile-time tests passed`。固件能编译和离线测试通过，不代表已经验证实机手感、配对或重连。

## 烧录（仅在明确要替换板上固件时）

1. 先备份需要保留的数据，关闭串口监视器。只接目标板，通过拔插前后设备管理器中的端口变化确认 COM 号。**`303A:1001` 不是 Chain Captain 独有的标识。**
2. 在工程目录执行下列命令，输入已核实的端口。编译期间不要更换设备；确认提示中的端口和设备实例无误后再同意写入。

```powershell
$port = Read-Host 'Chain Captain COM port'
.\build_flash.ps1 -Flash -Port $port
```

`-Flash` 与 `-Port` 必须同时提供。脚本要求系统中仅有一个匹配的在场串口且状态正常，在编译前和写入前核对端口及设备实例。它在独立临时目录重新编译，仅上传本次产物；编译失败、设备变化或端口不符时停止。`EraseFlash=none` 不做整片擦除，但不能保证其他固件的数据布局兼容。

CLI 上传配方包含硬复位，脚本不会再自动打开串口执行额外复位。上传成功不代表应用已经启动，请检查屏幕。如果停在下载模式，先关闭所有占用串口的工具、松开按键，再完整断电重启（注意电池供电）。不要为此整片擦除。需要恢复 Gotchi 时，按原备份随附的说明核对镜像、分区和写入地址，不要把应用镜像当作整片镜像写入地址 0。

## 配对与屏幕界面

1. 给 Chain Captain 上电，等待顶部状态栏 BLE 胶囊显示 `ADV`（青蓝色，串口日志输出 `BLE advertising`）。
2. Windows：设置 → 蓝牙和设备 → 添加设备 → 蓝牙。
3. 选择 **Chain Captain Mouse**。等待顶部 BLE 胶囊变为 `READY`（翠绿色，串口输出 `BLE ready`），并确认左下角显示 `CAL OK` 后再移动鼠标。

| 屏幕 BLE 胶囊 | 串口日志 | 含义 |
| --- | --- | --- |
| `ADV`（青蓝） | `BLE advertising` | 正在广播，等待主机连接 |
| `PAIRING`（琥珀） | `BLE pairing / waiting HID` | 已连接，正在等待配对加密、HID 输入报告订阅或初始中性报告入队 |
| `READY`（翠绿） | `BLE ready` | 链路已加密、主机已订阅且初始中性报告已入队，可以发送鼠标操作 |
| `OFFLINE`（珊瑚红） | `BLE offline` | 未连接且没有广播 |

屏幕采用 240×240 深海灰蓝卡片式布局：顶部左侧为 BLE 状态胶囊、右侧为带充电闪电标和百分比的矢量电池图标；主区域在常规态左侧显示动态体感雷达准星（含 `CAL OK` 与采样 `Hz` 角标，滚轮态切换为上下箭头轨，冻结态显示青色锁标，暂停态灰暗提示），右侧显示模式胶囊（`LIVE`/`SCROLL`/`FROZEN`/`PAUSED`）、8 格灵敏度阶梯条（`S1`–`S8`）和实时 `L`/`M`/`R` 按键灯；校准及调参时主区域切换为居中进度/警示/调参卡片；底部为圆角键帽提示栏。

系统显示“已连接”不一定代表 HID 已就绪。一次只使用一台主机；不要依赖该鼠标操作 BIOS 或开机前环境。

## 串口日志（可选）

使用 Python 3 和 pySerial（本机 3.5）。在工程目录运行，端口必填，第二个参数为打开成功后的读取秒数，默认 12，必须为有限正数：

```powershell
$port = Read-Host 'Chain Captain COM port'
python .\read_serial.py $port 12
```

工具会核对 `303A:1001`，对未出现或忙碌的端口重试约 8 秒。沿用此前实测设置：115200 波特，**打开前设置 `DTR=True`、`RTS=False`，打开后保持不变**。不要用会切换 DTR/RTS 的监视器，以免进入下载模式。

原始日志写入标准输出，`OPEN_OK`、`BYTES` 和错误信息写入标准错误。打开或读取失败返回非零退出码，按 Ctrl+C 可中止。固件在串口未连接或缓冲区不足时丢弃日志，不补发启动消息。BLE 层不直接输出 USB 日志，连接状态以屏幕和主循环的周期日志为准。
