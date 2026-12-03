#ifndef __MQ2_H
#define __MQ2_h

#define CAL_PPM		20.0f	//校准环境中PPM值
#define RL				5.0f	// 按模块丝印改
#define MQ2_VCC		3.3f	//电压
#define MQ2_DIV   1.0f  // 直连=1.0f，15k+20k 分压=1.75f
#define MQ2_PORT	GPIOA
#define MQ2_PIN		GPIO_Pin_0

void Adc_Init(void);
uint16_t Get_Adc(uint8_t ch);
uint16_t Get_Adc_Average(uint8_t ch,uint8_t times);
float MQ2_GetPPM(void);

#endif
