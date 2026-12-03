#include "stm32f10x.h"                  // Device header
#include "Delay.h"                      // 延时函数库
#include "OLED.h"                       // OLED显示屏驱动
#include <string.h>                     // 字符串处理库 (strstr, memset等)
#include "Ds18b20.h"                    // 温度传感器驱动(单探头)
#include "Esp8266.h"                    // ESP8266模块与MQTT协议相关函数
#include "Timer.h"                      // 定时器驱动
#include "LED.h"                        // 三色LED驱动
#include "Serial.h"                     // 串口驱动
#include "Mq2.h"                        // 烟雾传感器驱动
#include "Buzzer.h"                     // 有源蜂鸣器驱动
#include "Relay.h"                      // 充电回路继电器驱动
#include "Fan.h"                        // 降温风扇驱动
#include "hcsr501.h"                    // 人体红外驱动

// ==================== 报警等级 ====================
#define ALARM_NORMAL		0			//一切正常
#define ALARM_WARN			1			//警告：温度偏高 / 烟雾偏大
#define ALARM_DANGER		2			//危险：温度 / 烟雾超限

// ==================== 物模型标识符 ====================
// 【重要】程序会自动从云端下发的报文里学到它的真实名字(见 Cmd_Handle 最后一段)，
//   这里只是"还没收到过任何下发指令"时用来上报的默认值。
//   所以就算这里写错，你在 app 上按一次那个开关，程序就自动纠正了。
#define RELAY_KEY				"el_replay"

// ==================== 全局变量定义 ====================
uint8_t Mqtt_Publish_Flag = 0;    // 定时上报数据标志位 (定时器触发，1:需要上报, 0:不需要)
uint8_t GET_Data_Flag = 0;        // 获取传感器数据标志位 (定时器触发，1:需要采样, 0:不需要)

float temp = -1;                  // 温度(℃)，-1表示探头没找到或掉线
float Mq2 = 0;                    // 烟雾浓度(ppm)
uint8_t Human = 0;                // 人体红外 1:检测到有人
uint8_t AlarmLevel = ALARM_NORMAL;// 当前报警等级
uint8_t RelayState = 0;           // 充电回路继电器 1:通电(允许充电) 0:断电
uint8_t LedGreen = 0;             // 绿灯状态 1:亮 0:灭(上报和云端回执用)
uint8_t LedYellow = 0;            // 黄灯状态
uint8_t LedRed = 0;               // 红灯状态
uint8_t BuzzerState = 0;          // 蜂鸣器状态 1:响 0:停

uint8_t BuzzerManual = 0;         // 云端手动鸣响标志 1:保持响(正常/警告等级时生效)
uint8_t Display_Need = 1;         // 屏幕需要刷新的标志：数据变了才刷，避免一直占着I2C总线
volatile uint16_t HumanHold = 0;  // 人体红外保持计时(单位10ms)：检测到人置3000，30秒内都算"有人"
uint8_t LedManual = 0;            // 三色灯归属 0:按报警等级自动控制  1:以云端下发为准(手动接管)
uint8_t LastAlarmLevel = ALARM_NORMAL;	// 上一次的报警等级，用来判断"等级是否发生了变化"
static char s_relay_key[24] = RELAY_KEY;		//电源继电器的真实标识符(从云端报文里学到的，默认用 RELAY_KEY)

// ==================== 报警阈值 ====================
// 全部用volatile修饰：云端下发的配置指令可以在运行中直接改这些阈值
volatile float g_TempWarnTh  = 45.0f;		//温度警告 45℃
volatile float g_TempAlarmTh = 55.0f;		//温度报警 55℃
// 注意：MQ2_GetPPM() 输出的是ppm(不是ADC原始值)，下面的默认值按上电校准后估算，
// 接好实际烟源后请用串口打印的数值重新调整(越小越灵敏)
volatile float g_SmokeWarnTh  = 300.0f;	//烟雾警告
volatile float g_SmokeAlarmTh = 500.0f;	//烟雾报警

/*
 * 函数功能：采集所有传感器的数据
 * 说明：
 *   1. 只用了一颗 DS18B20(单总线只挂一个探头)，所以直接走 SKIP ROM(0xCC)，
 *      不用先读 ROM 编码；DS18B20_ReadTemperature() 内部已经包含了
 *      复位 → 转换(0x44) → 等750ms → 读暂存器(0xBE) 的完整时序。
 *   2. 人体红外不在这里读引脚！HC-SR501 每次触发的输出只有 1~2 秒(可重复触发模式约 2~4 秒)，
 *      而这里是 5 秒才采一次，直接读引脚会大量漏判 —— 这正是"很难检测到人"的原因。
 *      现在改成由 TIM2 的 1ms 中断每 10ms 采一次引脚并锁存 30 秒(见 HumanHold)，
 *      这里只取锁存结果，人走了 30 秒之后才恢复成"无人"。
 */
static void Sensor_Read(void)
{
	temp  = Ds18B20_ReadTemperature();		//温度(℃)，读失败返回 -1
	Mq2   = MQ2_GetPPM();							//烟雾浓度(ppm)
	Human = (HumanHold > 0) ? 1 : 0;			//人体红外：取中断里锁存的结果
}

/*
 * 函数功能：根据当前数据判断报警等级
 * 返回：结果写入全局变量 AlarmLevel
 */
static void Alarm_Check(void)
{
	if(temp >= g_TempAlarmTh || Mq2 >= g_SmokeAlarmTh)
	{
		AlarmLevel = ALARM_DANGER;		//危险：温度超限 / 烟雾超限
	}
	else if(temp >= g_TempWarnTh || Mq2 >= g_SmokeWarnTh)
	{
		AlarmLevel = ALARM_WARN;			//警告：温度偏高 / 烟雾偏大
	}
	else
	{
		AlarmLevel = ALARM_NORMAL;
	}
}

/*
 * 函数功能：把报警等级输出到三色灯、蜂鸣器、充电回路继电器
 *   0 正常：绿灯常亮
 *   1 警告：黄灯常亮(不响、不断电，先靠风扇降温，避免误断电影响充电)
 *   2 危险：红灯 + 蜂鸣器 + 断开充电回路
 * 说明：
 *   1. 危险等级必须立即切断充电回路，这是充电棚安全监测的核心动作；
 *   2. 报警解除后继电器**不会自动合闸**(安全考虑)：物模型里有电源继电器属性了，
 *      必须在 app 上下发 relay=true 才恢复供电(现场确认安全后再操作)，见 Cmd_Handle；
 *   3. 蜂鸣器是有源的，Buzzer_ON 内部已经按"低电平有效"处理；
 *      正常/警告等级下可以用云端 buzzer=true 手动让它一直响，危险等级会强制响(不允许静音)。
 *
 * ★三色灯：平时以云端为准，报警等级变化时本地接管
 *   1. 只要在手机上点过任意一盏灯(LedManual=1)，这里就不再每 5 秒刷灯，
 *      点成什么样就保持什么样，不会自己跳回绿色；
 *   2. 一旦报警等级发生变化(升或降)，立刻恢复"跟随等级"—— 报警优先，安全第一；
 *   3. "危险"等级下不接受手动点灯(见 Cmd_Handle)，红灯必须亮；
 *   4. 重新上电(复位)后 LedManual 归零，回到全自动。
 */
static void Alarm_Output(void)
{
	// ---------------- 1. 蜂鸣器 + 充电回路：永远按报警等级走(安全相关，不接受手动覆盖) ----------------
	if(AlarmLevel == ALARM_DANGER)
	{
		Buzzer_ON();						//蜂鸣器低电平有效，Buzzer_ON内部已处理
		Relay_OFF();						//切断充电回路，防止继续充电引发火灾
		RelayState = 0;
	}
	else
	{
		if(BuzzerManual)	Buzzer_ON();		//正常/警告等级下，云端手动鸣响会一直保持
		else							Buzzer_OFF();
	}
	BuzzerState = (AlarmLevel == ALARM_DANGER) || BuzzerManual;
	
	// ---------------- 2. 三色灯 ----------------
	// 【云端为主】只要你在 app 上点过灯(LedManual==1)，本地就不再每 5 秒刷灯，
	//   点成什么样就保持什么样，不会自己跳回绿色 —— 这就是你之前遇到的那个问题。
	// 【报警优先】但报警等级一旦发生变化(升或降)，灯立刻恢复"跟随等级"，
	//   这样温度/烟雾真出问题时灯一定跟着变，不会被之前的手动设置挡住。
	//   如果你连"等级变化"也不想让本地接管，把下面这个 if 删掉即可(纯云端控制)。
	if(AlarmLevel != LastAlarmLevel) LedManual = 0;
	LastAlarmLevel = AlarmLevel;
	
	if(LedManual == 0)
	{
		RED_LED_OFF();
		YELLOW_LED_OFF();
		GREEN_LED_OFF();
		
		if(AlarmLevel == ALARM_DANGER)		RED_LED_ON();
		else if(AlarmLevel == ALARM_WARN)	YELLOW_LED_ON();
		else										GREEN_LED_ON();
		
		//把灯的实际状态记录下来，上报和云端回执要用到
		LedRed    = (AlarmLevel == ALARM_DANGER);
		LedYellow = (AlarmLevel == ALARM_WARN);
		LedGreen  = (AlarmLevel == ALARM_NORMAL);
	}
}

/*
 * 函数功能：刷新OLED显示(128x64，8X16字体，一屏4行4列字符=64像素高)
 * 显示内容：
 *   Temp:xx.xC
 *   Smoke:xxxppm
 *   Hum:YES Fan:ON
 *   A:0 Rly:Y
 */
static void Display_Update(void)
{
	OLED_Clear();
	
	// 第1行：温度
	// 注意：OLED_ShowFloatNum 会自动在最前面加一个 '+' 或 '-' 号(占1个字符宽)，
	//       所以 "符号+2位整数+小数点+1位小数" 一共占 5*8=40 像素
	OLED_ShowString(0, 0, "Temp:", OLED_8X16);
	if(temp < 0)  OLED_ShowString(40, 0, " -- ", OLED_8X16);		//-1表示探头没找到/掉线
	else          OLED_ShowFloatNum(40, 0, temp, 2, 1, OLED_8X16);
	OLED_ShowString(80, 0, " C", OLED_8X16);
	
	// 第2行：烟雾浓度(4位数字，最大9999)；没联网时右端显示 OFF
	OLED_ShowString(0, 16, "Smoke:", OLED_8X16);
	OLED_ShowFloatNum(48, 16, Mq2, 3, 1, OLED_8X16);
	//OLED_ShowNum(48, 16, (uint32_t)Mq2, 4, OLED_8X16);
	if(Esp8266_Init_Success && Mqtt_Init_Success)
	{
		OLED_ShowString(100, 16, "ppm", OLED_8X16);		// 已联网
	}
	else
	{
		OLED_ShowString(96, 16, "OFF", OLED_8X16);		// 离线：本地照常监测报警，只是没上报
	}
	
	// 第3行：人体红外 / 风扇
	OLED_ShowString(0, 32, "Hum:", OLED_8X16);
	OLED_ShowString(32, 32, Human ? "YES" : "NO ", OLED_8X16);
	OLED_ShowString(64, 32, "Fan:", OLED_8X16);
	OLED_ShowString(96, 32, Fan_GetStatus() ? "ON " : "OFF", OLED_8X16);
	
	// 第4行：报警等级 / 充电继电器 / 蜂鸣器
	OLED_ShowString(0, 48, "A:", OLED_8X16);
	OLED_ShowNum(16, 48, AlarmLevel, 1, OLED_8X16);
	OLED_ShowString(32, 48, "Rly:", OLED_8X16);
	OLED_ShowString(64, 48, RelayState ? "Y" : "N", OLED_8X16);
	OLED_ShowString(80, 48, "BZ:", OLED_8X16);
	OLED_ShowString(112, 48, BuzzerState ? "Y" : "N", OLED_8X16);
	
	OLED_Update();
}

/*
 * 函数功能：把当前所有状态上报到OneNET
 * 说明：沿用原来 2-3 工程的写法 —— 一个属性一条报文(平台兼容性最好，哪条丢了也看得出来)。
 *       物模型标识符：temp / mq2 / human / buzzer / fan / 电源继电器 / green_led / yellow_led / red_led
 *       (电源继电器的名字在 s_relay_key 里，是程序从云端下发报文里学到的)
 * 
 * 【为什么中间要塞一个判断】
 *       一条报文最坏要等 2 秒(等模块回 OK)，9 条就十几秒。
 *       手机 app 下发指令后等回执是有超时的，如果这时正好在上报，
 *       回执被推到后面才发，app 就会提示"下发失败"。
 *       所以两条之间看一眼缓存：云端有新指令就立刻退出这一轮，
 *       剩下的属性下一次上报再补 —— 上报晚几秒没关系，回执必须快。
 */
static void Report_Data(void)
{
	struct
	{
		char *id;
		uint8_t type;
		float value;
	} item[9];
	uint8_t n = 0, i;
	
	item[n].id = "temp";			item[n].type = FLOAT;	item[n].value = temp;				n++;	//温度
	item[n].id = "mq2";				item[n].type = INT;		item[n].value = Mq2;				n++;	//烟雾(取整)
	item[n].id = "human";			item[n].type = BOOL;		item[n].value = Human;			n++;	//人体红外
	item[n].id = "buzzer";			item[n].type = BOOL;		item[n].value = BuzzerState;	n++;	//蜂鸣器
	item[n].id = "fan";				item[n].type = BOOL;		item[n].value = Fan_GetStatus();n++;	//风扇
	item[n].id = s_relay_key;		item[n].type = BOOL;		item[n].value = RelayState;		n++;	//电源继电器(名字从云端学)
	item[n].id = "green_led";		item[n].type = BOOL;		item[n].value = LedGreen;		n++;	//绿灯
	item[n].id = "yellow_led";		item[n].type = BOOL;		item[n].value = LedYellow;		n++;	//黄灯
	item[n].id = "red_led";			item[n].type = BOOL;		item[n].value = LedRed;			n++;	//红灯
	
	for(i = 0; i < n; i++)
	{
		Mqtt_Publish_Data(item[i].id, item[i].type, item[i].value, NULL);
		
		if(i + 1 < n)
		{
			Delay_ms(200);			//两条之间留点空隙，别把模块的发送缓冲挤满
			
			// 云端有新指令等着就先撤，交给 Cmd_Handle 立刻回执
			if(strstr(USART1_RX_BUF, "/property/set") != NULL) return;
		}
	}
}

/*
 * 函数功能：从"属性名之后"的位置解析出开关值
 * 参数说明：
 *   p：Cmd_GetName 交出来的指针(指向属性名后面的引号/反斜杠/冒号)
 * 返回值：1 表示 true(或数字1)  2 表示 false(或数字0)  0 表示没解析出来
 * 
 * 报文有两种写法，都要支持：
 *   1. 标准物模型：{"params":{"fan":{"value":true}}}
 *   2. 简化写法　：{"params":{"fan":true}}
 * 而且有的固件会把报文的引号转义成 \" ，所以这里【不找关键字】，而是
 * 直接从指针往后跳过引号/反斜杠/空白/冒号：遇到 '{' 就在花括号里找 value，
 * 最后读 true/false/1/0 —— 这样转不转义、格式怎么变都能读懂。
 */
static uint8_t Cmd_ParseValue(char *p)
{
	char *v;
	
	if(p == NULL || p[0] == 0) return 0;
	
	while(*p == '\\' || *p == '"' || *p == ' ' || *p == '\t' || *p == ':') p++;
	
	if(*p == '{')								//有 value 这一层
	{
		v = strstr(p, "value");
		if(v != NULL)
		{
			p = strchr(v, ':');
			if(p == NULL) return 0;
			p++;
		}
		else										//没有 value：取花括号里第一个冒号后面的
		{
			p = strchr(p, ':');
			if(p == NULL) return 0;
			p++;
		}
		while(*p == '\\' || *p == '"' || *p == ' ' || *p == '\t') p++;
	}
	
	if(strncmp(p, "true", 4) == 0)	return 1;
	if(strncmp(p, "false", 5) == 0)	return 2;
	if(*p == '1')						return 1;
	if(*p == '0')						return 2;
	
	return 0;
}
/*
 * 函数功能：从云端报文里取出"属性名"，并把指针带到值的那一边
 * 参数说明：
 *   json ：镜像数组 Usart1_Rx_Tmep 里的整包报文
 *   name ：输出，属性名(不带引号)，如 "el_replay"
 *   size ：name 的容量
 *   after：输出，指向属性名后面的位置(交给 Cmd_ParseValue 继续解析)
 * 返回值：1 取到了，0 报文里没有 params
 * 
 * 【为什么这么写】OneNET 里属性的"标识符"是你自己起的，程序把名字写死的话，
 *   云上改个名字程序就不认了(电源继电器这次就是这个问题)。
 *   所以这里不写死：先把属性名抓出来，再按名字分发。
 * 【兼容】有的固件会把报文里的引号转义成 \" ，所以遇到反斜杠也当引号跳过。
 */
static uint8_t Cmd_GetName(char *json, char *name, uint16_t size, char **after)
{
	char *p;
	uint16_t i = 0;
	
	p = strstr(json, "params");
	if(p == NULL) return 0;
	p = strchr(p, ':');								//"params" 后面的冒号
	if(p == NULL) return 0;
	while(*p != 0 && *p != '{') p++;				//params 的左花括号
	if(*p == 0) return 0;
	p++;													//进入 params 里面
	
	// 跳过空白和转义符，停在属性名的左引号上
	while(*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == '\\') p++;
	if(*p != '"') return 0;
	p++;
	
	while(*p != 0 && *p != '"' && *p != '\\' && i < size - 1)	//拷属性名(不带引号)
	{
		name[i++] = *p++;
	}
	name[i] = 0;
	
	*after = p;										//交出去：后面解析值从这里开始
	return (i > 0) ? 1 : 0;
}
/*
 * 函数功能：处理云端下发的指令(蜂鸣器/风扇/电源继电器/三色灯)
 * 
 * 【整体流程】
 *   1. Mqtt_Get_Msg("/property/set") —— 只认"属性设置"这个话题的报文，
 *      我们自己的上报走的是 /property/post，绝不会被误当成指令；
 *   2. Cmd_GetName() 取出属性名 —— 不写死，你在 OneNET 里怎么起名都能对上；
 *   3. Cmd_ParseValue() 读出 true/false；
 *   4. 按名字分发 → 执行动作 → 回执(set_reply) → 上报真实状态。
 * 
 * 【电源继电器】物模型里其它名字是固定的，剩下不认识的那个就是电源继电器，
 *   程序会把它的名字记到 s_relay_key 里，以后上报都用这个真名 ——
 *   否则平台会以"属性不存在"把数据丢掉。
 * 
 * 【为什么要先回执】
 *   手机 app 按下开关后只等几秒，拿不到 set_reply 就报"下发失败"。
 *   所以只要报文是真的，无论我们认不认识这个属性，都先回执，再干活。
 */
static void Cmd_Handle(void)
{
	char name[24] = {0};				//从报文里读出来的属性名(不带引号)
	char *after = NULL;				//属性名后面的位置
	char *report_key = NULL;		//最后要上报哪个属性( NULL 表示只回执不上报 )
	char platform_id[20] = {0};
	uint16_t n;
	uint8_t mode;
	uint8_t new_state = 0;
	
	// 1. 抓一条属性设置报文(没有就返回，什么都不做)
	if(Mqtt_Get_Msg("/property/set") == 0) return;
	
	// 2. 先取报文 id，再取属性名 + 值
	//    【为什么先取 id】万一报文格式超出预期、下面解析不出属性名，
	//      也要把 id 找出来给平台回一条 set_reply —— 不回执 app 就会一直等到超时、提示"下发失败"。
	Esp_Get_MsgId(Usart1_Rx_Tmep, platform_id, sizeof(platform_id));
	if(Cmd_GetName(Usart1_Rx_Tmep, name, sizeof(name), &after) == 0)
	{
		if(platform_id[0] != 0) Mqtt_Publish_SetReply(platform_id);
		return;
	}
	mode = Cmd_ParseValue(after);
	if(mode == 0)
	{
		// 报文抓到了、但值不是 true/false(比如给数值型属性下发)：
		// 照样先回执 —— app 只等这条回执，不回它就提示"下发失败"
		if(platform_id[0] != 0) Mqtt_Publish_SetReply(platform_id);
		return;
	}
	
	Serial_Printf(2, "云端指令:%s = %d\r\n", name, mode);	//调试口打印，方便看报文是不是真的收到了
	
	n = strlen(name);
	
	// 3. 按属性名分发
	if(strcmp(name, "buzzer") == 0)
	{
		// true=响  false=停；危险等级下报警不能静音，下一轮 Alarm_Output 会再拉响
		if(mode == 1) { BuzzerManual = 1; Buzzer_ON(); }
		else          { BuzzerManual = 0; Buzzer_OFF(); }
		BuzzerState = (AlarmLevel == ALARM_DANGER) ? 1 : BuzzerManual;
		new_state = BuzzerState;
		report_key = "buzzer";
	}
	else if(strcmp(name, "fan") == 0)
	{
		// true=强制开(仍受烟雾/报警联锁)  false=强制关(温度降到32℃以下后自动恢复"按温度自动")
		if(mode == 1)	g_FanForce = 1;
		else					g_FanForce = 0;
		Fan_Update(temp, Mq2, AlarmLevel);			//立刻按新设定动作一次，不用等5秒
		new_state = Fan_GetStatus();
		report_key = "fan";
	}
	else if(strcmp(name, "green_led") == 0)
	{
		if(AlarmLevel != ALARM_DANGER)
		{
			if(mode == 1) { GREEN_LED_ON();  LedGreen = 1; }
			else          { GREEN_LED_OFF(); LedGreen = 0; }
			LedManual = 1;									//点过之后灯就归云端管
		}
		new_state = LedGreen;
		report_key = "green_led";
	}
	else if(strcmp(name, "yellow_led") == 0)
	{
		if(AlarmLevel != ALARM_DANGER)
		{
			if(mode == 1) { YELLOW_LED_ON();  LedYellow = 1; }
			else          { YELLOW_LED_OFF(); LedYellow = 0; }
			LedManual = 1;
		}
		new_state = LedYellow;
		report_key = "yellow_led";
	}
	else if(strcmp(name, "red_led") == 0)
	{
		if(AlarmLevel != ALARM_DANGER)					//危险等级下红灯本地强制亮
		{
			if(mode == 1) { RED_LED_ON();  LedRed = 1; }
			else          { RED_LED_OFF(); LedRed = 0; }
			LedManual = 1;
		}
		new_state = LedRed;
		report_key = "red_led";
	}
	else if(strcmp(name, "temp") == 0 || strcmp(name, "mq2") == 0 || strcmp(name, "human") == 0)
	{
		// 只读属性：平台一般不会下发，真下发了也只回执、不改数据
		report_key = NULL;
	}
	else
	{
		// 4. 不认识的属性 = 电源继电器(名字你在云上怎么起都行)
		if(mode == 1)										//true = 合闸
		{
			if(AlarmLevel != ALARM_DANGER)			//危险等级下禁止合闸，只回执不上电
			{
				Relay_ON();
				RelayState = 1;
			}
		}
		else													//false = 断电(任何时候都允许)
		{
			Relay_OFF();
			RelayState = 0;
		}
		
		// 记住真实标识符：物模型里叫 el_replay 也好、relay 也好，
		// 上报必须用云端那个真名，不然平台会当成"未知属性"丢掉
		if(n < sizeof(s_relay_key))
		{
			strcpy(s_relay_key, name);
		}
		
		new_state = RelayState;
		report_key = s_relay_key;
	}
	
	// 5. 先回执(app 只等这个)，再上报真实状态
	if(platform_id[0] != 0) Mqtt_Publish_SetReply(platform_id);
	
	if(report_key != NULL)
	{
		Delay_ms(200);		//回执和上报之间隔一下，别让模块背靠背发；
		Mqtt_Publish_Data(report_key, BOOL, new_state, NULL);
	}
	
	Display_Need = 1;
}
/*
 * 函数功能：连接网络(WiFi + MQTT)，各自最多重试3次
 * 说明：
 *   1. 失败也会返回，不会把程序卡在这里 —— 网断了本地照样要能报警；
 *   2. 主循环里每30秒调一次，网络恢复后会自动开始上报；
 *   3. 有重试时屏幕上会显示第几次，方便现场判断是模块没供电、还是WiFi密码错了。
 */
static void Network_Connect(void)
{
	uint8_t retry = 0;
	
	// ---------------- 1. 连WiFi ----------------
	while(retry < 3)
	{
		Esp8266_Init();										// AT测试 → 复位 → CWMODE=1 → CWJAP
		if(Esp8266_Init_Success) break;
		
		retry++;
		OLED_Clear();
		OLED_ShowString(0, 0, "WiFi FAILED", OLED_8X16);
		OLED_ShowString(0, 16, "retry:", OLED_8X16);
		OLED_ShowNum(56, 16, retry, 1, OLED_8X16);
		OLED_Update();
		Delay_ms(3000);
	}
	if(Esp8266_Init_Success == 0) return;		// 连不上就先回主循环做本地监测
	
	// ---------------- 2. 连MQTT(OneNET) ----------------
	retry = 0;
	while(retry < 3)
	{
		Mqtt_Init();											// 三元组 → MQTTCONN → 订阅set主题
		if(Mqtt_Init_Success) break;
		
		retry++;
		OLED_Clear();
		OLED_ShowString(0, 0, "MQTT FAILED", OLED_8X16);
		OLED_ShowString(0, 16, "retry:", OLED_8X16);
		OLED_ShowNum(56, 16, retry, 1, OLED_8X16);
		OLED_Update();
		Delay_ms(3000);
		Esp8266_Init();										// MQTT连不上时把WiFi也重连一次
	}
}

// ==================== 主函数 ====================
int main(void)
{
	/* ---------------- 1. 硬件及模块初始化 ---------------- */
	OLED_Init();        // 初始化OLED屏幕
	LED_Init();         // 初始化三色LED(红PB12/黄PB13/绿PB14)
	Buzzer_Init();      // 初始化蜂鸣器(有源，低电平响)
	Relay_Init();       // 初始化充电回路继电器(PB1)
	Fan_Init();         // 初始化风扇继电器(PB10)
	HCSR501_Init();     // 初始化人体红外(PB0)
	Timer_Init();       // 初始化定时器2 (产生1ms中断)
	Ds18b20_Init();     // 初始化DS18B20温度传感器(PA1)
	Adc_Init();         // 初始化ADC1_CH0，用于MQ-2烟雾传感器
	Delay_ms(100);      // 等传感器上电稳定
	
	// 上电默认允许充电，只有在报警等级2时才由 Alarm_Output 断开
	Relay_ON();
	RelayState = 1;
	
	// OLED先给个开机画面，方便确认屏是好的
	OLED_Clear();
	OLED_ShowString(0, 0, "Charging Shed", OLED_8X16);
	OLED_ShowString(0, 16, "Monitor  Init..", OLED_8X16);
	OLED_Update();
	Delay_ms(800);
	
	/* ---------------- 2. 联网：先连WiFi，再连MQTT ---------------- */
	// 最多各重试3次；连不上也继续往下走。
	// 原因：这是安全监测设备，网断了也得能本地声光报警，不能卡在联网这一步。
	// 主循环里每30秒会自动再试一次，网络恢复后自动开始上报(见下面的 net_tick)。
	Network_Connect();
	
	/* ---------------- 3. 进主循环前先采一次，屏幕上立刻就有真实数据 ---------------- */
	Sensor_Read();
	Alarm_Check();
	Alarm_Output();
	Fan_Update(temp, Mq2, AlarmLevel);
	Display_Update();
	
	/* ---------------- 4. 主循环 ---------------- */
	uint16_t net_tick = 0;		// 离线重连计时：每采样一次加1，加到6(约30秒)重连一次
	uint8_t skip_cnt = 0;		// 因为"缓存里有待处理指令"而跳过上报的连续次数(兜底用)
	while(1)
	{
		// 1. 定时采样 + 判断报警 + 输出报警 + 控制风扇
		//    采样要占用约0.8秒(等DS18B20转换)，放在这里不影响定时器计时
		if(GET_Data_Flag == 1)
		{
			GET_Data_Flag = 0;				// 清除标志位
			Sensor_Read();					// 读取全部传感器
			Alarm_Check();					// 重新判断报警等级
			Alarm_Output();					// 驱动三色灯/蜂鸣器/继电器
			Fan_Update(temp, Mq2, AlarmLevel);	// 风扇：联锁 → 手动 → 回差
			
			// 充电回路：危险等级时 Alarm_Output 已经断电了(RelayState=0)；
			// 报警解除后这里【不自动合闸】—— 物模型里已经有电源继电器了，
			// 由现场人员在 app 上点 relay=true 恢复供电(见 Cmd_Handle)。
			// (以前没有这个属性，才要在这里连续30秒正常后自动合闸，现在不需要了)
			
			Display_Need = 1;				// 数据变了，标记需要刷屏
			
			// 网络没连上时，每30秒(6×5秒采样)重连一次；连上了就一直保持
			if(Esp8266_Init_Success && Mqtt_Init_Success)
			{
				net_tick = 0;
			}
			else
			{
				net_tick++;
				if(net_tick >= 6)
				{
					net_tick = 0;
					Network_Connect();
					Display_Need = 1;		// 重连后把屏幕刷回正常显示
				}
			}
		}
		
		// 2. 检查云端是否下发了新指令(蜂鸣器/风扇/三色灯)
		Cmd_Handle();
		
		// 3. 定时把全部状态上报(默认15秒一次)
		if(Mqtt_Publish_Flag == 1)
		{
			// 离线时直接丢掉这次上报：标志位每10秒还会再来，
			// 等网连上了自然就接着报，不用额外等待
			if((Esp8266_Init_Success == 0) || (Mqtt_Init_Success == 0))
			{
				Mqtt_Publish_Flag = 0;
			}
			// 上报函数一开头会清空串口接收缓存，如果此时里面正躺着一条云端指令，
			// 就会被直接吞掉。所以先看缓存里有没有 "property/set"(真正的下发指令)。
			// 【注意】这里千万不能判断 '{'：模块订阅了 post/reply，
			// 每上报一次平台都会回一条 {"id":..,"code":200,...}，
			// 里面就带 '{'。用 '{' 判断的话缓存里永远有 '{'，
			// 这一圈就永远跳过 → 现象就是"只有第一次上报成功，之后再也不上报"。
			else if(strstr(USART1_RX_BUF, "/property/set") == NULL)
			{
				skip_cnt = 0;		// 正常报上去了，跳过计数清零
				Mqtt_Publish_Flag = 0;		// 清除标志位
				Report_Data();
				
				// 上报完把缓存里的应答垃圾(OK/"+MQTTSUBRECV.../post/reply")清掉，
				// 免得越堆越满把下一次下发的指令挤没；
				// 但如果里面正躺着一条云端下发指令，就留着交给下一圈的 Cmd_Handle。
				if(strstr(USART1_RX_BUF, "/property/set") == NULL) Esp_RxClear();
				
				// 连续 3 条报文都发不出去(等不到模块的 ">" 或 "OK")，
				// 说明 MQTT 其实已经断了 —— 这时候标志位还是 1、平台却收不到，
				// 表现就是"数据不动了"。把它当成离线处理，逼主循环去重连。
				if(Mqtt_Publish_Fail >= 3)
				{
					Mqtt_Publish_Fail = 0;
					Mqtt_Init_Success = 0;	// 标记离线，主循环会走重连流程
					net_tick = 6;					// 下一圈立刻重连，不用再等30秒
					Display_Need = 1;			// 屏幕上把联网状态刷成 OFF
				}
			}
			else
			{
				// 兜底：万一缓存里那条 "指令" 我们压根识别不了(或者处理完没清干净)，
				// 就会一直被上面这个条件挡着、永远不上报。连续挡 5 次(50秒)就强制清缓存。
				if(++skip_cnt >= 5)
				{
					skip_cnt = 0;
					Esp_RxClear();
				}
			}
		}
		
		// 4. 只有在数据或状态变化时才刷屏
		//    OLED_Update() 一次要往I2C总线上推1KB(400kHz下约20多毫秒)，
		//    如果每圈都刷，主循环一半以上时间都在等屏幕，指令响应会变慢
		if(Display_Need == 1)
		{
			Display_Need = 0;
			Display_Update();
		}
	}
}

/* ---------------- 定时器2中断服务函数 ---------------- */
// 定时器配置为 1ms 进一次中断
void TIM2_IRQHandler(void)
{
	static uint16_t time = 0;             // 用于数据上报计时
	static uint16_t get_data_time = 0;    // 用于读取传感器计时
	static uint8_t  pir_tick = 0;         // 人体红外采样分频(10ms 一次)
	
	// 检查定时器更新中断标志位
	if(TIM_GetITStatus(TIM2, TIM_IT_Update) == SET)
	{
		time++;
		get_data_time++;
		
		// 每 10ms 采一次人体红外引脚：HC-SR501 每次触发高电平只维持 1~4 秒，
		// 5 秒一次的采样会漏掉大半，所以在中断里持续盯着，并锁存 30 秒(3000×10ms)。
		// 这样人走过之后，app 上"有人"还能保持半分钟，不会一闪就没。
		if(++pir_tick >= 10)
		{
			pir_tick = 0;
			if(GPIO_ReadInputDataBit(HCSR501_PORT, HCSR501_PIN))	HumanHold = 3000;
			else if(HumanHold > 0)												HumanHold--;
		}
		
		// 计满 15000 次 (15秒)，触发上报标志位
		// 【改周期就改这一行】5000=5秒，10000=10秒，30000=30秒(time 是 uint16_t，最大 65535 即65秒)
		if(time == 15000)
		{
			time = 0;
			Mqtt_Publish_Flag = 1;
		}
		
		// 计满 5000 次 (5秒)，触发采样标志位
		if(get_data_time == 5000)
		{
			get_data_time = 0;
			GET_Data_Flag = 1;
		}
		
		// 清除中断标志位
		TIM_ClearITPendingBit(TIM2, TIM_IT_Update);
	}
}
