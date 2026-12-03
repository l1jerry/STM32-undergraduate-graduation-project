# 基于物联网的电动自行车充电棚安全监测系统

> **2-4 实践板**（Keil MDK 工程）—— STM32F103C8T6 + DS18B20 + MQ-2 + HC-SR501 + ESP-01S，通过 MQTT 接入 OneNET 物模型，实现充电棚的温度 / 烟雾 / 人体监测、三级声光报警、异常断电与自动通风。

![MCU](https://img.shields.io/badge/MCU-STM32F103C8T6-blue)
![Cloud](https://img.shields.io/badge/Cloud-OneNET-00a4ff)
![Protocol](https://img.shields.io/badge/Protocol-MQTT%20%2F%20AT-green)
![IDE](https://img.shields.io/badge/IDE-Keil%20MDK%205-orange)

---

## 一、项目简介

电动自行车充电棚在夜间长时间充电，存在**电池过热、线路老化冒烟、起火**等风险。本工程把"**监测 → 判级 → 本地处置 → 上云 → 远程干预**"做成一条闭环：

- **监测**：DS18B20 测环境温度，MQ-2 测烟雾浓度，HC-SR501 测区域内是否有人；
- **判级**：按阈值把状态分成「正常 / 警告 / 危险」三级；
- **本地处置**：三级对应的声光提示，**危险时立即切断充电回路**，高温时自动开风扇降温；
- **上云**：ESP-01S 走 AT 指令 + MQTT，把 9 个属性上报到 OneNET；
- **远程干预**：手机 App 可远程开关风扇、蜂鸣器和三色灯，以及**手动恢复充电回路**。

设计上有一条贯穿始终的原则：**网络是增强项，不是必需项**。断网时本地采样、判级、报警、断电全部照常工作，联网后自动补报，不需要人工重启。

### 主要特点

| 特点 | 说明 |
|---|---|
| 裸机、无 RTOS | 全部逻辑在 `main()` 主循环 + TIM2 1ms 中断里，代码量小、易移植 |
| 采集与上报解耦 | 5 s 采样、15 s 上报，互不阻塞 |
| 报警本地优先 | 断网、平台故障都不影响本地声光报警与断电 |
| 断电不自动合闸 | 危险解除后必须由人工在 App 上确认恢复，符合充电棚安全规程 |
| 标识符自学习 | 电源继电器在云端的属性名不用改代码，程序会从下发报文里学到真实名字 |
| 串口"分界线"机制 | 发 AT 指令时不再清空接收缓存，避免把云端下发指令一起抹掉 |
| 掉线自愈 | 连续 3 条上报失败即判定 MQTT 掉线，自动重连 |

### 固件规模（`Listings/Project.map`，2026-11-22 构建）

| 项目 | 占用 | 容量 |
|---|---|---|
| Code + RO Data | 30 176 B ≈ **29.5 KB** | 64 KB Flash |
| RW Data + ZI Data | 5 864 B ≈ **5.7 KB** | 20 KB SRAM |
| 编译结果 | **0 Error / 0 Warning** | — |

---

## 二、功能一览

| 功能 | 实现方式 | 备注 |
|---|---|---|
| 温度监测 | DS18B20 单总线，分辨率 0.0625 ℃ | 读失败返回 `-1`，屏幕显示 `--` |
| 烟雾监测 | MQ-2 模拟输出 → ADC1_CH0，30 次平均 → ppm | ppm 为相对估算值，需现场标定 |
| 人体检测 | TIM2 中断每 10 ms 采一次 PIR，锁存 30 s | 解决 5 s 轮询漏判的问题 |
| 本地显示 | 0.96" OLED（128×64，软件 I2C） | 4 行：温度 / 烟雾 / 人体+风扇 / 等级+继电器+蜂鸣器 |
| 三级报警 | 阈值比较，判定顺序：危险 → 警告 → 正常（见 6.1） | 绿 / 黄 / 红三色灯 + 有源蜂鸣器 |
| 充电回路保护 | 继电器 PB1，危险等级立即断开 | 上电默认闭合；断开后不自动恢复 |
| 自动降温 | 风扇继电器 PB10，35 ℃ 开 / 32 ℃ 停 | 烟雾或危险等级时强制停风并锁定 |
| 云端上报 | 9 条属性报文 / 15 s | 每条独立 JSON，便于定位丢包 |
| 云端控制 | 订阅 `property/set`，解析后执行并回执 | 支持蜂鸣器、风扇、三色灯、电源继电器 |
| 断线重连 | WiFi / MQTT 各重试 3 次；离线每 30 s 自动重连 | 上报连续失败 3 次也会触发重连 |
| 离线降级 | 联网失败不阻塞主流程 | 烟雾行右端显示 `OFF` |

---

## 三、系统架构

```mermaid
flowchart LR
    subgraph SENSE["感知层"]
        T["DS18B20<br/>温度"]
        G["MQ-2<br/>烟雾"]
        P["HC-SR501<br/>人体"]
    end

    subgraph CORE["控制层 STM32F103C8T6"]
        M["采样 / 判级 / 联锁"]
        D["OLED 本地显示"]
    end

    subgraph ACT["执行层"]
        L["三色 LED"]
        B["有源蜂鸣器"]
        R["充电回路继电器"]
        F["风扇继电器"]
    end

    subgraph NET["网络层"]
        E["ESP-01S<br/>AT 指令"]
        O[("OneNET<br/>物模型")]
        A["手机 App"]
    end

    T --> M
    G --> M
    P --> M
    M --> D
    M --> L
    M --> B
    M --> R
    M --> F
    M <-->|USART1 115200| E
    E <-->|MQTT/TCP| O
    O <--> A
```

**数据流**：传感器 → 5 s 采样 → 判级 → 本地执行器（立即动作）→ 15 s 上报 → App。云端指令则反向走 `App → OneNET → ESP-01S → USART1 → Cmd_Handle()`，执行后先回执（`set_reply`）再补报真实状态。

---

## 四、硬件设计

### 4.1 元器件清单

| 类别 | 型号 | 数量 | 作用 |
|---|---|---|---|
| 主控 | STM32F103C8T6 最小系统板（72 MHz，64 KB/20 KB） | 1 | 采集、判级、控制、协议 |
| 温度 | DS18B20 防水探头（4.7 kΩ 上拉） | 1 | 环境温度 |
| 烟雾 | MQ-2 模块（AO 模拟输出） | 1 | 烟雾浓度 |
| 人体 | HC-SR501 热释电模块 | 1 | 区域内是否有人 |
| 显示 | 0.96" SSD1306 OLED，I2C 4 针 | 1 | 本地数据 |
| 通信 | ESP-01S（ESP8266，AT 固件） | 1 | WiFi + MQTT |
| 执行 | 5 V 单路继电器模块 ×2 | 2 | 充电回路、风扇 |
| 报警 | 有源蜂鸣器（低电平触发） | 1 | 声音报警 |
| 指示 | 5 mm 红 / 黄 / 绿 LED + 220 Ω | 3 | 状态指示 |
| 电源 | 12 V 输入 → 5 V/2 A，3.3 V LDO ×2 | 1 套 | 逻辑 3.3 V 与 ESP 独立 3.3 V |

### 4.2 引脚分配

| 功能 | 引脚 | 配置 | 有效电平 | 定义位置 |
|---|---|---|---|---|
| OLED SCL | PB8 | 开漏输出（软件 I2C） | — | `Hardware/OLED.c` |
| OLED SDA | PB9 | 开漏输出（软件 I2C） | — | `Hardware/OLED.c` |
| DS18B20 DQ | PA1 | 推挽输出模拟 1-Wire | — | `Hardware/Ds18b20.h` |
| MQ-2 AO | PA0 | ADC1_IN0，239.5 周期采样 | 模拟量 | `Hardware/Mq2.h` |
| HC-SR501 OUT | PB0 | 下拉输入 | **高 = 有人** | `Hardware/hcsr501.h` |
| 红灯 | PB12 | 推挽输出 | 高 = 亮 | `Hardware/LED.h` |
| 黄灯 | PB13 | 推挽输出 | 高 = 亮 | `Hardware/LED.h` |
| 绿灯 | PB14 | 推挽输出 | 高 = 亮 | `Hardware/LED.h` |
| 蜂鸣器 | PB5 | 推挽输出 | **低 = 响** | `Hardware/Buzzer.h` |
| 充电回路继电器 | PB1 | 推挽输出 | 高 = 吸合 | `Hardware/Relay.h` |
| 风扇继电器 | PB10 | 推挽输出 | 高 = 吸合 | `Hardware/Fan.h` |
| ESP-01S RX ← MCU | PA9 | USART1_TX，复用推挽 | 115200 8N1 | `Hardware/Serial.c` |
| ESP-01S TX → MCU | PA10 | USART1_RX，上拉输入 | 115200 8N1 | `Hardware/Serial.c` |
| 调试串口 TX | PA2 | USART2_TX，复用推挽 | 115200 8N1 | `Hardware/Serial.c` |
| 调试串口 RX | PA3 | USART2_RX，上拉输入 | 115200 8N1 | `Hardware/Serial.c` |

> 注意 TX/RX 是**交叉连接**：MCU 的 PA9 接模块 RX，PA10 接模块 TX。

### 4.3 电气注意事项

1. **必须共地**：ESP-01S、传感器、继电器模块与主控共 GND，否则 AT 通信会随机失败。
2. **ESP-01S 单独供电**：发射瞬间电流可达 350–400 mA，与 MCU 共用一颗 LDO 会把 3.3 V 拉塌导致复位。建议单独一颗 AMS1117-3.3 + 470 µF 电解电容（详见 `../../数据上云/电源模块设计.md`）。
3. **MQ-2 的 AO 不能直接接 5 V 电平**：PA0 是 ADC 输入，不耐 5 V。若模块用 5 V 供电，AO 需经 **15 kΩ / 20 kΩ 分压**，并把 `MQ2_DIV` 改为 `1.75f`；若模块用 3.3 V 供电可直连（灵敏度会下降）。
4. **继电器触发极性**：代码按"**高电平吸合**"编写（`Relay_ON()` / `Fan_ON()` 都是 `GPIO_SetBits`）。若使用常见的低电平触发模块，动作会相反，需要改驱动或在模块端加反相。
5. **蜂鸣器是有源的**，代码按低电平有效处理；若模块自带三极管且为高电平触发，需在 `Buzzer.c` 里反转。
6. **HC-SR501 用 5 V 供电时输出约为 3.3 V 高电平**，可直接接 PB0；模块上的两个电位器分别调"延时"和"灵敏度"，延时建议调到最小（触发 1–2 s 即可，锁存由软件完成）。
7. **DS18B20 必须接 4.7 kΩ 上拉**；总线较长或探头增多时，可把 `Ds18b20_Init()` 的推挽输出改为开漏输出。

---

## 五、软件结构

### 5.1 目录

```
2-4 实践板/
├── Project.uvprojx          # Keil MDK 工程（Target 1 / STM32F103C8）
├── Project.uvoptx           # 调试器与目标配置（ST-Link）
├── keilkill.bat             # 清理编译中间文件
├── Start/                   # 启动文件、CMSIS、system_stm32f10x.c（SYSCLK 72 MHz）
├── Library/                 # ST 标准外设库 V3.5（未用到的外设在链接时被丢弃）
├── System/
│   ├── Delay.c/.h           # SysTick 微秒/毫秒/秒延时
│   └── Timer.c/.h           # TIM2 1 ms 中断
├── Hardware/
│   ├── OLED.c/.h            # 江协科技 SSD1306 驱动 V2.0（软件 I2C）
│   ├── OLED_Data.c/.h       # 字模（8×16 ASCII + 16×16 汉字）
│   ├── Serial.c/.h          # USART1/2 驱动 + RXNE 中断 + 1 KB 缓冲
│   ├── Esp8266.c/.h         # AT 指令、MQTT、OneNET 上报/下发/回执
│   ├── Ds18b20.c/.h         # 1-Wire 时序、单探头读取、多探头 Search ROM
│   ├── Mq2.c/.h             # ADC 初始化、30 次平均、ppm 换算
│   ├── hcsr501.c/.h         # PIR 初始化 + 多数表决（备用接口）
│   ├── LED.c/.h             # 三色灯
│   ├── Buzzer.c/.h          # 有源蜂鸣器
│   ├── Relay.c/.h           # 充电回路继电器
│   └── Fan.c/.h             # 风扇继电器 + 自动控制策略
├── User/
│   ├── main.c               # 业务主流程（717 行）
│   ├── stm32f10x_it.c/.h    # 异常/中断向量模板
│   └── stm32f10x_conf.h     # 标准库配置
├── Objects/                 # 编译输出（不应入库）
└── Listings/                # map / listing（不应入库）
```

### 5.2 模块职责

| 模块 | 职责 | 对外接口 |
|---|---|---|
| `System/Delay.c` | SysTick 轮询延时 | `Delay_us/ms/s()` |
| `System/Timer.c` | TIM2 1 ms 更新中断 | `Timer_Init()` |
| `Hardware/Serial.c` | 双串口收发、中断收包 | `Serial_Init/SendString/Printf()` |
| `Hardware/Esp8266.c` | WiFi 连接、MQTT 三元组、发布/订阅、报文解析 | `Esp8266_Init/Mqtt_Init/Mqtt_Publish_Data/Mqtt_Get_Msg/...` |
| `Hardware/Ds18b20.c` | 1-Wire 底层时序 + 温度换算 | `Ds18B20_ReadTemperature()`、`Ds18b20_Search/ReadTempByIndex()` |
| `Hardware/Mq2.c` | ADC 采样与 ppm 计算 | `Adc_Init/MQ2_GetPPM()` |
| `Hardware/Fan.c` | 风扇联锁/手动/回差三级策略 | `Fan_Update(temp, smoke, alarm)` |
| `User/main.c` | 采样、判级、执行、上报、指令分发、显示 | `main()`、`TIM2_IRQHandler()` |

### 5.3 时间基准与主循环

```text
TIM2（1 ms 中断）
 ├─ 每 10 ms ：读 PIR 引脚 → 高电平则 HumanHold = 3000，否则递减
 ├─ 每 5 s   ：GET_Data_Flag = 1        （采样）
 └─ 每 15 s  ：Mqtt_Publish_Flag = 1    （上报）

main() 主循环
 ├─ GET_Data_Flag → 采样(≈0.8 s，含 DS18B20 750 ms 转换)
 │                  → 判级 → 输出(灯/蜂鸣器/继电器) → 风扇 → 标脏屏幕
 ├─ Cmd_Handle()   → 每圈轮询云端下发指令
 ├─ Mqtt_Publish_Flag → 逐条上报 9 个属性（条间 200 ms）
 └─ Display_Need   → 仅在数据/状态变化时刷屏
```

**关键数字**（改周期只需动这几行）：

| 参数 | 默认值 | 位置 |
|---|---|---|
| 采样周期 | 5 s（5 000 × 1 ms） | `User/main.c:708` |
| 上报周期 | 15 s（15 000 × 1 ms） | `User/main.c:701` |
| 人体锁存 | 30 s（3 000 × 10 ms） | `User/main.c:695` |
| 离线重连 | 30 s（6 × 5 s 采样） | `User/main.c:603` |

> `time` / `get_data_time` 是 `uint16_t`，最大 65 535 ms（约 65 s），改周期不要超过这个上限。

**为什么刷屏要"按需"**：`OLED_Update()` 一次要往 I2C 推 1 KB，400 kHz 下约 20 多毫秒。每圈都刷会让主循环一半以上时间在等屏幕，云端指令的响应明显变慢，所以用 `Display_Need` 标记，只在数据变化时刷新。

---

## 六、核心逻辑

### 6.1 三级报警与执行器联锁

判定顺序是"先危险、再警告、否则正常"（`Alarm_Check()`，`User/main.c:79`）：

| 等级 | 触发条件 | 红灯 | 黄灯 | 绿灯 | 蜂鸣器 | 充电继电器 | 风扇 |
|---|---|---|---|---|---|---|---|
| 0 正常 | 温度 < 45 ℃ 且 烟雾 < 300 ppm | 灭 | 灭 | **亮** | 停（可云端手动鸣响） | 保持（上电为闭合） | 按温度自动 |
| 1 警告 | 温度 ≥ 45 ℃ 或 烟雾 ≥ 300 ppm | 灭 | **亮** | 灭 | 停（可云端手动鸣响） | 保持 | 高温时开；**烟雾达到警告值立即停风** |
| 2 危险 | 温度 ≥ 55 ℃ 或 烟雾 ≥ 500 ppm | **亮** | 灭 | 灭 | **强制响，不可静音** | **立即断开** | **强制停风并锁定** |

设计取舍：

- **警告不直接断电**：避免夜间误动作导致整棚无法充电，先靠黄灯提示 + 风扇降温；
- **危险必须断电**：这是充电棚安全监测的核心动作，`Alarm_Output()` 里没有任何条件能跳过它；
- **蜂鸣器在危险等级不可静音**：云端下发 `buzzer=false` 只改 `BuzzerManual`，下一轮 `Alarm_Output()` 仍会拉响。

### 6.2 风扇控制（`Hardware/Fan.c`）

判断顺序**不能调换**：

```text
1. 安全联锁：烟雾 ≥ 300 ppm 或 等级 == 2  →  g_FanForce = 0，停风，返回
2. 手动优先：g_FanForce == 1 → 开；== 0 → 关（降到 ≤32 ℃ 自动交回自动）
3. 温度回差：≥35 ℃ 开，≤32 ℃ 停，中间 3 ℃ 保持原状态
```

- 回差 3 ℃ 是为了防止在 35 ℃ 附近反复启停；
- 联锁时把 `g_FanForce` 锁成 `0`：报警解除后风扇也不会立刻转，要等温度降到 ≤32 ℃ 才交回自动控制；期间可在 App 上下发 `fan=true` 立即恢复；
- 手动"关"只在当前这段有效：温度降到 32 ℃ 以下自动恢复"按温度自动"，否则用户点一次关，风扇就再也不自动降温了。

### 6.3 人体检测：中断采样 + 30 s 锁存

HC-SR501 每次触发的高电平只维持 1–4 s，而采样是 5 s 一次，直接读引脚会大量漏判。因此：

- 在 TIM2 的 1 ms 中断里**每 10 ms** 读一次 PB0；
- 读到高电平就把 `HumanHold` 置为 3000（30 s），否则每 10 ms 递减；
- `Sensor_Read()` 只取 `HumanHold > 0` 作为结果。

效果：人走过之后，App 上"有人"还能保持半分钟，不会一闪就没。`HCSR501_IsHuman()`（7 次采样、≥4 次为高的多数表决）保留作单模块测试用。

### 6.4 三色灯：云端为主，报警优先

| 情形 | 行为 |
|---|---|
| 从未手动点灯（`LedManual = 0`） | 每轮按报警等级刷新颜色 |
| 在 App 上点过任意一盏灯 | `LedManual = 1`，本地不再覆盖，点成什么样保持什么样 |
| 报警等级发生变化（升或降） | `LedManual` 清零，立刻恢复"跟随等级" |
| 危险等级 | 不接受云端点灯，红灯本地强制亮 |

这样既解决了"手动点灯后 5 秒又跳回绿色"的问题，又保证真出问题时灯一定跟着报警走。

### 6.5 充电回路：断电后不自动合闸

- 上电默认 `Relay_ON()`（允许充电），`RelayState = 1`；
- 进入危险等级 → `Relay_OFF()`，`RelayState = 0`；
- **报警解除后不会自动合闸**：旧版本是"连续 30 s 正常自动合闸"，现在物模型里有电源继电器属性，改由现场人员在 App 上确认后下发 `true` 恢复供电。

### 6.6 网络与 MQTT

**连接流程**（`Esp8266_Init()` → `Mqtt_Init()`）：

```text
AT               → 模块在线检测（6 s）
AT+RST           → 软复位
AT+CWMODE=1      → STA 模式
AT+CWJAP="SSID","PASS"  → 连热点，轮询 WIFI CONNECTED / WIFI GOT IP（10 s）
AT+MQTTUSERCFG=0,1,"设备ID","产品ID","Token",0,0,""
AT+MQTTCONN=0,"mqtts.heclouds.com",1883,1
AT+MQTTSUB=0,"$sys/{产品ID}/{设备ID}/thing/property/post/reply",0
AT+MQTTSUB=0,"$sys/{产品ID}/{设备ID}/thing/property/set",1     ← QoS 1，指令不丢
```

WiFi 与 MQTT 各最多重试 3 次，失败就返回主循环（本地监测不受影响），之后每 30 s 重连一次。

**上报**：`AT+MQTTPUBRAW=0,".../property/post",<len>,0,0` → 等 `>`（1 s）→ 发 JSON → 等 `OK`（2 s）。

- 一条报文一个属性，共 9 条，条间 200 ms；
- 每条报文的 `id` 用自增计数器，避免平台把固定 id 当成重复消息丢弃；
- 两条之间检查缓存里有没有 `/property/set`，有就**立刻退出本轮上报**去处理指令——上报晚几秒没关系，回执必须快。

**掉线判定**：连续 3 条报文等不到 `>` 或 `OK`（`Mqtt_Publish_Fail >= 3`），判定 MQTT 已断，清 `Mqtt_Init_Success` 并让主循环立即重连，避免"标志位还是 1、平台却收不到，数据看起来不动了"。

### 6.7 串口缓存："分界线"而不是清空

早期写法在每条 AT 指令前 `memset(USART1_RX_BUF)`，副作用是**正在发送的那一秒内云端下发的指令被直接抹掉**，App 就提示"下发失败"。

现在的做法：

- `Esp_RxMark()` 只记下当前接收长度作为分界线；
- `Esp_WaitReap()` 只从分界线之后找应答，避免命中上一条指令残留的 `OK` / `>`；
- 发送完成后**不清缓存**，把处理权交给主循环的 `Mqtt_Get_Msg()`；
- 只有确认"没有待处理指令"时才调用 `Esp_RxClear()`；缓存过半（>600 B）且不含 `/property/set` 时自动清理，防止 AT 应答把 1 KB 缓冲塞满。

> 判断缓存里有没有指令**只能用 `"/property/set"`**，不能用 `'{'`：平台对每次上报都会回 `{"id":..,"code":200,..}`，带 `{`。用 `{` 判断会永远跳过上报。

### 6.8 离线降级

| 状态 | 本地监测 | 上云 | 屏幕 |
|---|---|---|---|
| WiFi / MQTT 都正常 | ✔ | ✔ | 烟雾行显示 `ppm` |
| 任一失败 | ✔ | ✘（丢弃本轮标志位） | 烟雾行显示 `OFF` |

断网期间 `Mqtt_Publish_Flag` 照常置位但直接清零，不做排队缓存；网络恢复后从下一周期开始正常上报。

---

## 七、OneNET 物模型与协议

### 7.1 属性表

| 标识符 | 类型 | 方向 | 含义 | 备注 |
|---|---|---|---|---|
| `temp` | float | 上报 | 温度 ℃ | `-1` 表示探头掉线 |
| `mq2` | int | 上报 | 烟雾 ppm | 上报时取整，屏幕保留 1 位小数 |
| `human` | bool | 上报 | 是否有人 | 30 s 锁存 |
| `buzzer` | bool | 双向 | 蜂鸣器 | 危险等级下不可关闭 |
| `fan` | bool | 双向 | 风扇 | 受烟雾/危险联锁 |
| `el_replay` | bool | 双向 | 充电回路继电器 | **默认名，实际名字从云端学习**（见 7.5） |
| `green_led` | bool | 双向 | 绿灯 | 危险等级下不接受控制 |
| `yellow_led` | bool | 双向 | 黄灯 | 同上 |
| `red_led` | bool | 双向 | 红灯 | 同上 |

### 7.2 上报报文

主题：`$sys/{产品ID}/{设备ID}/thing/property/post`

```json
{"id":"12","params":{"temp":{"value":26.5}}}
```

实际发送的是**一条属性一包**，9 个属性对应 9 条报文。

### 7.3 下发报文

主题：`$sys/{产品ID}/{设备ID}/thing/property/set`（QoS 1）

```json
{"id":"86","version":"1.0","params":{"fan":{"value":true}}}
```

解析做了三重兼容：

- 标准物模型 `{"params":{"fan":{"value":true}}}` 与简化写法 `{"params":{"fan":true}}` 都支持；
- 引号被转义成 `\"` 也能解析（跳过 `\` 和 `"`）；
- `id` 只在上报前的 `params` 之前找，避免抓到上报回执里的 `123456`。

### 7.4 回执（set_reply）

主题：`$sys/{产品ID}/{设备ID}/thing/property/set_reply`

```json
{"id":"86","code":200,"msg":"user_succ"}
```

**先回执、再干活**：只要报文能解析出 `id`，无论属性认不认识，都先回执。App 只等这条回执，不回就提示"下发失败/设备响应超时"。

### 7.5 电源继电器标识符自学习

OneNET 的属性标识符由用户自己起名，写死会导致"云上改个名程序就不认"。因此：

1. 认识 `buzzer / fan / green_led / yellow_led / red_led / temp / mq2 / human`；
2. **剩下不认识的那个属性就当成电源继电器**，把名字记进 `s_relay_key[24]`；
3. 之后上报都用这个真名，否则平台会以"属性不存在"丢弃数据。

默认值 `el_replay` 只在"从未收到过任何下发指令"时使用。也就是说：云上叫 `relay` 还是 `el_replay` 都可以，**在 App 上按一次那个开关，程序就自动纠正了**。

---

## 八、编译与烧录

### 8.1 环境

| 项目 | 要求 |
|---|---|
| IDE | Keil MDK 5（uVision 5） |
| 编译器 | ARM Compiler 5（工程 `uAC6 = 0`） |
| 器件包 | Keil.STM32F1xx_DFP（STM32F103C8） |
| 库 | STM32F10x Standard Peripheral Library V3.5（已随工程提供） |
| 调试器 | ST-Link（工程默认 `ST-LINKIII-KEIL_SWO`） |

工程关键配置：`Device = STM32F103C8`、`USE_STDPERIPH_DRIVER`、优化 `-O1`、不使用 MicroLIB、`system_stm32f10x.c` 中 `SYSCLK_FREQ_72MHz`（HSE 8 MHz × 9）。

### 8.2 步骤

1. 打开 `Project.uvprojx`；
2. 按需修改 `Hardware/Esp8266.h` 中的 WiFi 与 OneNET 三元组（见第九节）；
3. `Project → Options for Target → Output` 勾选 **Create HEX File**（工程当前为关闭，`Objects/` 里没有 hex）；
4. `F7` 编译（应为 0 Error / 0 Warning）；
5. ST-Link 接 SWD（SWDIO/SWCLK/GND/3.3V），`BOOT0 = 0`，`F8` 下载；
6. 复位运行；用 USB-TTL 接 **PA2/PA3**（115200 8N1）可看调试日志。

### 8.3 调试口输出示例

```text
AT测试:
AT测试正常
模块复位
开启STA模式
连接WIFI
...
连接WIFI成功
esp-01s-Sucess
设置用户属性
连接OneNET服务器
订阅设备属性上报主题
订阅设备设置主题
MQTT-sucess
发送数据成功
云端指令:fan = 1
set_reply发送成功
```

---

## 九、配置项速查

| 配置 | 位置 | 默认值 | 说明 |
|---|---|---|---|
| WiFi 名称 / 密码 | `Hardware/Esp8266.h:9-10` | `REDMIK` / `******` | **必须改成现场 2.4 GHz 热点** |
| 产品 ID | `Hardware/Esp8266.h:11` | `60X435TpU7` | OneNET 产品 ID |
| 设备 ID | `Hardware/Esp8266.h:12` | `mytext` | OneNET 设备名称 |
| 鉴权 Token | `Hardware/Esp8266.h:13` | 见文件 | 有效期至 2035-11-07，过期需重新生成 |
| 温度警告 / 报警 | `User/main.c:50-51` | 45 ℃ / 55 ℃ | `volatile`，可运行中改 |
| 烟雾警告 / 报警 | `User/main.c:54-55` | 300 / 500 ppm | 需按现场标定后调整 |
| 风扇开 / 停温度 | `Hardware/Fan.c:6-7` | 35 ℃ / 32 ℃ | 3 ℃ 回差 |
| MQ-2 校准 ppm | `Hardware/Mq2.h:4` | 20.0 | 洁净空气中的标定值 |
| MQ-2 负载电阻 RL | `Hardware/Mq2.h:5` | 5.0 kΩ | 按模块丝印修改 |
| MQ-2 分压系数 | `Hardware/Mq2.h:7` | 1.0 | 15 k+20 k 分压时改 1.75 |
| 电源继电器默认名 | `User/main.c:25` | `el_replay` | 收到下发后自动纠正 |
| 上报 / 采样 / 锁存 / 重连 | `User/main.c:701/708/695/603` | 15 s / 5 s / 30 s / 30 s | 见 5.3 |

> ⚠️ **安全提醒**：WiFi 密码与 OneNET Token 目前以明文写在 `Hardware/Esp8266.h` 里。若要把工程上传到公开仓库，请先把这几行改成占位符，并**在 OneNET 控制台重新生成 Token**（旧 Token 已随源码泄露）。

---

## 十、上电与使用

### 10.1 上电流程

1. 屏幕显示开机画面 `Charging Shed / Monitor Init..`（约 0.8 s）；
2. 依次尝试连 WiFi（失败显示 `WiFi FAILED / retry:n`）和 MQTT（`MQTT FAILED / retry:n`）；
3. 无论是否联网，都会采一次数据并进入主循环——**断网也能正常报警**；
4. 联网成功时烟雾行右端显示 `ppm`，离线显示 `OFF`。

### 10.2 OLED 界面

```text
Temp: 26.5 C          ← 探头掉线时显示 " -- "
Smoke: 123.4ppm       ← 离线时右端显示 OFF
Hum:NO  Fan:OFF       ← 人体（30 s 锁存）/ 风扇状态
A:0 Rly:Y BZ:N        ← 报警等级 / 充电继电器 / 蜂鸣器
```

### 10.3 App 操作

| 操作 | 下发 | 效果 |
|---|---|---|
| 开 / 关风扇 | `fan = true/false` | `true` 强制开（仍受烟雾联锁）；`false` 强制关，降到 32 ℃ 以下恢复自动 |
| 鸣响 / 静音 | `buzzer = true/false` | 正常/警告等级下有效；危险等级强制响 |
| 点灯 | `green_led / yellow_led / red_led` | 点过之后灯归云端管；报警等级变化时本地夺回；危险等级下红灯强制亮 |
| 恢复充电 | `el_replay = true`（或你实际起的名字） | 仅非危险等级可合闸；`false` 任何时候都立即断电 |

---

## 十一、故障排查

| 现象 | 可能原因 | 处理 |
|---|---|---|
| 卡在 `AT-ERROR` | 模块没供电、TX/RX 接反、波特率不对、固件不是 AT 版 | 测 3.3 V 供电与共地；PA9→模块 RX、PA10←模块 TX；确认 115200 |
| `WIFI-ERROR` | SSID/密码错、热点是 5 GHz、信号弱 | ESP8266 只支持 **2.4 GHz**；靠近路由器重试 |
| `SET-USERATTRIB-ERROR` | 三元组不匹配、Token 过期 | 核对产品 ID / 设备名 / Token；在 OneNET 重新生成 |
| `LINK-ONENET-ERROR` | 网络不通、设备被禁用、设备 ID 被另一台设备占用 | 先用手机热点验证；检查平台设备状态与在线设备列表 |
| `SUBSCRIBE-*-ERROR` | 主题拼错、产品/设备 ID 不一致 | 主题格式：`$sys/{产品ID}/{设备ID}/thing/property/...` |
| App 下发提示"超时/失败" | 没回 `set_reply`，或 `id` 解析错 | 看串口是否打印 `云端指令:` 和 `set_reply发送成功`；确认报文里有 `params` |
| 数据只报一次就不动了 | 缓存里残留应答导致被 `strstr` 挡住（旧 bug） | 现已用 `/property/set` 判断 + 连续 5 次强制清缓存兜底；查 `Mqtt_Publish_Fail` 日志 |
| 温度一直 `--` | DS18B20 未接、缺 4.7 kΩ 上拉、时序被打断 | 检查 PA1 接线与上拉；单独测探头 |
| 烟雾值恒为 0 或离谱 | AO 未接、分压系数不对、未预热、R0 在污染空气中校准 | MQ-2 需预热 20–30 min；**上电时必须在洁净空气中**完成首次采样（R0 只校准一次） |
| 检测不到人 | PIR 延时电位器太短、供电不足、镜头被挡 | 延时调到最小、5 V 供电、确认 PB0 有高电平跳变 |
| 继电器动作相反 | 用了低电平触发模块 | 改驱动电平或在模块端反相 |
| 上报成功但 App 不显示 | 物模型标识符不一致 | 除电源继电器可自学习外，其余 8 个名字必须与平台一致 |

---

## 十二、已知限制与改进方向

**当前限制**

1. **凭据明文**：WiFi 密码与 OneNET Token 硬编码在头文件里（见第九节安全提醒）。
2. **单探头**：`DS18B20_MAX = 2`，多探头 `Search / StartConvert / ReadTempByIndex` 接口已实现但未启用，`Sensor_Read()` 走的是 SKIP ROM 单探头路径。
3. **裸机阻塞**：DS18B20 转换要阻塞 750 ms，单条上报最坏要等 `>` 1 s + `OK` 2 s；这期间到达的云端指令要等当前动作结束，回执延迟最坏约 2–3 s。
4. **无时间戳**：没有 RTC/NTP，上报数据的时间由 OneNET 侧打点。
5. **上报偏多**：9 个属性 9 条报文，15 s 一轮；`Mqtt_Publish_Json()` 已实现整包上报但未启用，可显著降低流量。
6. **无看门狗**：未启用 IWDG，程序跑飞只能靠复位。
7. **无 OTA**：升级需拆机接 SWD。
8. **状态不持久化**：掉电后继电器状态、报警等级、手动接管标志全部复位（符合"重新上电回到全自动"的预期）。
9. **`.gitignore` 有合并冲突残留**：文件里同时存在 `<<<<<<< HEAD` / `=======` / `>>>>>>>` 两套规则，Git 会按冲突后的内容解析，忽略规则可能不生效，建议清理。
10. **MQ-2 无温湿度补偿**：ppm 为相对估算，只适合做趋势与阈值判断，不能当计量值。

**可扩展方向**

- 接入明火（火焰）传感器，与烟雾做双重验证；
- 增加 RTC 或 NTP，让上报带本地时间；
- 启用多探头，分别监测"插座区 / 充电区"；
- 上报改整包 JSON，并加断网缓存队列（Flash/EEPROM）；
- 加 IWDG 与独立复位原因记录；
- 阈值改为云端下发配置（`g_TempWarnTh` 等已是 `volatile`，只差解析分支）。

---

## 十三、参考资料

- 江协科技《0.96 寸 OLED 显示屏驱动程序（4 针脚 I2C 接口）》V2.0 — <https://jiangxiekeji.com/tutorial/oled.html>
- STMicroelectronics《STM32F10x Standard Peripheral Library》V3.5.0
- OneNET 物模型 MQTT 接入文档（属性上报 / 设置 / 回执主题）
- 乐鑫《ESP-AT 指令集》（`AT+MQTTPUBRAW` / `AT+MQTTSUB` / `AT+MQTTCONN`）

**配套文档**（工作区，描述的是早期 EMQX 版本，硬件与电源部分仍可参考）：

- `../../数据上云/制作流程.md`
- `../../数据上云/电源模块设计.md`

**版本记录**

| 日期 | 内容 |
|---|---|
| 2026-11-22 | 当前版本：OneNET 物模型、三级报警、标识符自学习、断线自愈；编译 0 Error / 0 Warning，固件约 29.6 KB |
