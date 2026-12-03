#include "stm32f10x.h"                  // Device header
#include "Fan.h"

// ==================== 降温参数 ====================
// 用volatile修饰：云端下发配置指令时可以在运行中直接改这些值
volatile float g_FanOnTemp  = 35.0f;		//≥35℃ 开风扇
volatile float g_FanOffTemp = 32.0f;		//≤32℃ 停风扇，中间3℃回差，避免在临界温度反复启停
volatile int8_t g_FanForce  = -1;				//-1:自动  0:强制关  1:强制开

extern volatile float g_SmokeWarnTh;		//烟雾警告阈值(定义在main.c)

static uint8_t Fan_State=0;								//风扇当前状态 1:转 0:停

void Fan_Init(void)
{
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB,ENABLE);
	
	GPIO_InitTypeDef GPIO_InitStruct;
	GPIO_InitStruct.GPIO_Mode=GPIO_Mode_Out_PP;
	GPIO_InitStruct.GPIO_Pin=FAN_PIN;
	GPIO_InitStruct.GPIO_Speed=GPIO_Speed_50MHz;
	
	GPIO_Init(FAN_PIN_PORT,&GPIO_InitStruct);
	
	GPIO_ResetBits(FAN_PIN_PORT,FAN_PIN);		//上电默认先关风扇
	Fan_State=0;
}

void Fan_ON(void)
{
	GPIO_SetBits(FAN_PIN_PORT,FAN_PIN);			//继电器高电平吸合
	Fan_State=1;
}

void Fan_OFF(void)
{
	GPIO_ResetBits(FAN_PIN_PORT,FAN_PIN);
	Fan_State=0;
}

void Fan_Toggle(void)
{
	if(Fan_State)	Fan_OFF();
	else					Fan_ON();
}

/* 
 * 函数功能：读取风扇当前状态
 * 返回值：1 表示正在转，0 表示停着
 */
uint8_t Fan_GetStatus(void)
{
	return Fan_State;
}

/* 
 * 函数功能：降温风扇自动控制(核心逻辑)
 * 参数说明：
 *   temp：当前温度(℃)，-1表示探头掉线
 *   smoke：烟雾浓度
 *   alarm：报警等级 0正常 1警告 2危险
 * 
 * 【判断顺序不能反】：
 *   1. 先看"能不能开" —— 有烟、已经报警时一律停风并锁定为强制关，
 *      否则会出现"已经冒烟了风扇还在转"这种危险情况；
 *   2. 再看"要不要手动开关"(g_FanForce 由云端指令改)；
 *   3. 最后才按温度回差自动控制。
 * 
 * g_FanForce 的三个取值：
 *   -1 自动：按 35℃/32℃ 回差自己决定
 *    0 强制关：不管温度多高都停(安全联锁也是把它设成 0)；
 *              温度降到 32℃ 以下会自动退回 -1(否则手动关一次就再也不自动降温了)
 *    1 强制开：只要没触发安全联锁就一直转
 */
void Fan_Update(float temp,float smoke,uint8_t alarm)
{
	// 1. 安全联锁：烟雾达到警告值、或已进入危险等级 → 立即停风
	//    同时把 g_FanForce 锁成 0(强制关)：按流程要求"报警解除前风扇不会重新启动"，
	//    现场确认安全后，手机端下发 fan=true 才会重新转；
	//    下发 fan=false 也是强制关，等温度降到 32℃ 以下自动回到温度控制
	if(smoke>=g_SmokeWarnTh || alarm==2)
	{
		g_FanForce=0;
		Fan_OFF();
		return;
	}
	
	// 2. 手动优先(只有安全时才允许手动)
	if(g_FanForce==1)
	{
		Fan_ON();
		return;
	}
	else if(g_FanForce==0)
	{
		Fan_OFF();
		// 已经凉下来了(≤32℃)就交回自动：否则用户在 app 上点一次"关"，
		// 风扇就永远不再自动降温了 —— 这里让"强制关"只管"现在这段时间"
		if(temp<=g_FanOffTemp) g_FanForce=-1;
		return;
	}
	
	// 3. 自动：≥35℃ 开，≤32℃ 停，中间那3℃保持原状态
	if(temp>=g_FanOnTemp)				Fan_ON();
	else if(temp<=g_FanOffTemp)	Fan_OFF();
}
