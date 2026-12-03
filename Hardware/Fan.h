#ifndef __FAN_H
#define __FAN_H

#define FAN_PIN_PORT	GPIOB
#define FAN_PIN				GPIO_Pin_10

//降温参数(volatile：云端下发指令运行中也能改)
extern volatile float g_FanOnTemp;		//启动温度(℃)
extern volatile float g_FanOffTemp;		//停止温度(℃)，比启动温度低3℃形成回差
extern volatile int8_t g_FanForce;		//-1自动  0强制关  1强制开

void Fan_Init(void);
void Fan_ON(void);
void Fan_OFF(void);
void Fan_Toggle(void);
uint8_t Fan_GetStatus(void);
//自动控制：temp温度(℃)  smoke烟雾  alarm报警等级(0正常1警告2危险)
//判断顺序固定为：安全联锁 → 手动指令 → 温度回差
void Fan_Update(float temp,float smoke,uint8_t alarm);

#endif
