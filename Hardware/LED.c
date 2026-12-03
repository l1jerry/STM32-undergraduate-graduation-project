#include "stm32f10x.h"                  // Device header
#include "LED.h"

void LED_Init(void)
{
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB,ENABLE);
	
	GPIO_InitTypeDef GPIO_InitStruct;
	GPIO_InitStruct.GPIO_Mode=GPIO_Mode_Out_PP;
	GPIO_InitStruct.GPIO_Pin=RED_PIN|YELLOW_PIN|GREEN_PIN;
	GPIO_InitStruct.GPIO_Speed=GPIO_Speed_50MHz;
	
	GPIO_Init(LED_PIN_PORT,&GPIO_InitStruct);
	
	GPIO_ResetBits(LED_PIN_PORT,RED_PIN);				//红色灯
	GPIO_ResetBits(LED_PIN_PORT,YELLOW_PIN);		//黄色灯
	GPIO_ResetBits(LED_PIN_PORT,GREEN_PIN);			//绿色灯
}

//三种颜色的亮
void RED_LED_ON(void)
{
	GPIO_SetBits(LED_PIN_PORT,RED_PIN);
}

void YELLOW_LED_ON(void)
{
	GPIO_SetBits(LED_PIN_PORT,YELLOW_PIN);
}

void GREEN_LED_ON(void)
{
	GPIO_SetBits(LED_PIN_PORT,GREEN_PIN);
}

//三种颜色的灭
void RED_LED_OFF(void)
{
	GPIO_ResetBits(LED_PIN_PORT,RED_PIN);
}

void YELLOW_LED_OFF(void)
{
	GPIO_ResetBits(LED_PIN_PORT,YELLOW_PIN);
}

void GREEN_LED_OFF(void)
{
	GPIO_ResetBits(LED_PIN_PORT,GREEN_PIN);
}
