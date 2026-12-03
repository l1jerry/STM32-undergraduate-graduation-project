#include "stm32f10x.h"                  // Device header
#include "hcsr501.h"

void HCSR501_Init(void)
{
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB,ENABLE);
	
	GPIO_InitTypeDef GPIO_InitStruct;
	GPIO_InitStruct.GPIO_Mode=GPIO_Mode_IPD;
	GPIO_InitStruct.GPIO_Pin=HCSR501_PIN;
	GPIO_InitStruct.GPIO_Speed=GPIO_Speed_50MHz;
	
	GPIO_Init(HCSR501_PORT,&GPIO_InitStruct);
}

/* 多数表决：采样 7 次，≥4 次为高 → 有人
 * 7 次 × ~10ms ≈ 70ms，远小于模块 0.5s 起的输出保持，不会漏判
 *
 * 注意：现在 main.c 已经改成在 TIM2 的 1ms 中断里每 10ms 采一次引脚、
 *       并把"有人"锁存 30 秒(HumanHold)，因为 5 秒才调一次本函数会漏掉
 *       HC-SR501 只有 1~4 秒的输出脉冲。本函数保留备用(单独测试模块时很方便)。
 */
uint8_t HCSR501_IsHuman(void)
{
	uint8_t cnt=0;
	for(uint8_t i = 0; i < 7; i++)
	{
		if(GPIO_ReadInputDataBit(HCSR501_PORT,HCSR501_PIN))	cnt++;
		for(volatile uint32_t d = 0; d < 72000; d++);
	}
	return (cnt >= 4)? 1:0;
}
