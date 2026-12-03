#include "stm32f10x.h"                  // Device header
#include "Delay.h"
#include "Ds18b20.h"

//初始化引脚
//注意：这里用的是推挽输出(Out_PP)，靠"输出高/输出低 + 读IDR"来模拟1-Wire时序，
//      江协原版代码就是这么写的，DS18B20模块自带的4.7k上拉就够用；
//      如果以后总线拉得很长、或者探头数量加多出现读不到ROM，可以改成 GPIO_Mode_Out_OD(开漏)
void Ds18b20_Init(void)
{
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA,ENABLE);
	
	GPIO_InitTypeDef GPIO_InitStruct;
	GPIO_InitStruct.GPIO_Mode=GPIO_Mode_Out_PP;
	GPIO_InitStruct.GPIO_Pin=DS18B20_PIN;
	GPIO_InitStruct.GPIO_Speed=GPIO_Speed_50MHz;
	GPIO_Init(DS18B20_PIN_PORT,&GPIO_InitStruct);
	
	GPIO_SetBits(DS18B20_PIN_PORT,DS18B20_PIN);		//总线先拉高(空闲态)
	
}

//初始化DS18B20：
//发送复位脉冲到1-Wire总线，以初始化通信。 
//检测复位脉冲后的返回存在脉冲，确认DS18B20在线。
u8 Ds18b20_Reset(void)
{
	GPIO_ResetBits(DS18B20_PIN_PORT,DS18B20_PIN);
	Delay_us(750);
	GPIO_SetBits(DS18B20_PIN_PORT,DS18B20_PIN);
	Delay_us(70);
	if(GPIO_ReadInputDataBit(DS18B20_PIN_PORT,DS18B20_PIN)==1)
	{
		Delay_us(200);
		return 0;
	}
	else
	{
		Delay_us(200);
		return 1;
	}
}


// DS18B20写入一位 0/1
void Ds18b20_WriteBit(uint8_t bit)
{
	if(bit)
	{
		GPIO_ResetBits(DS18B20_PIN_PORT,DS18B20_PIN);
		Delay_us(5);
		GPIO_SetBits(DS18B20_PIN_PORT,DS18B20_PIN);
		Delay_us(60);
	}
	else
	{
		GPIO_ResetBits(DS18B20_PIN_PORT,DS18B20_PIN);
		Delay_us(60);
		GPIO_SetBits(DS18B20_PIN_PORT,DS18B20_PIN);
		Delay_us(5);
	}
}


// DS18B20读取一位 0/1
uint8_t Ds18b20_ReadBit(void)
{
	uint8_t bit_value=0;
	GPIO_ResetBits(DS18B20_PIN_PORT,DS18B20_PIN);
	Delay_us(2);
	GPIO_SetBits(DS18B20_PIN_PORT,DS18B20_PIN);
	Delay_us(13);
	if(GPIO_ReadInputDataBit(DS18B20_PIN_PORT,DS18B20_PIN)==1)
	{
		bit_value=1;
		Delay_us(50);
		return bit_value;
	}
	else
	{
		Delay_us(50);
		return bit_value;
	}
	
}

// DS18B20写入一个字节
void Ds18b20_WriteByte(uint8_t byte)
{
	for(uint8_t i=0; i<8;	i++)
	{
		uint8_t bit=(byte >>i) &0x01;
		Ds18b20_WriteBit(bit);
	} 
}

// DS18B20读取一个字节
uint8_t Ds18b20_ReadByte(void)
{
	uint8_t byte=0;
	for(uint8_t i=0; i<8; i++)
	{
		uint8_t bit=Ds18b20_ReadBit();
		byte|=(bit << i);
	}
	return byte;
}

// DS18B20读取温度
float Ds18B20_ReadTemperature(void)
{
	uint8_t low, high;
	int16_t raw_temp;
	
	Ds18b20_Init();
	
	if(Ds18b20_Reset()==0)
	{
		return -1;
	}
	
	Ds18b20_WriteByte(0xcc);
	Ds18b20_WriteByte(0x44);
	
	Delay_ms(750);
	
	if(Ds18b20_Reset()==0)
	{
		return -1;
	}
	
	Ds18b20_WriteByte(0xcc);
	Ds18b20_WriteByte(0xbe);
	
	low=Ds18b20_ReadByte();
	high=Ds18b20_ReadByte();
	
	raw_temp=((int16_t)high << 8 )|low;
	
	if(raw_temp== -32768)
	{
		return -1;
	}
	
	if(raw_temp & 0x8000)
	{
		raw_temp = ~raw_temp;
		raw_temp +=1;
		raw_temp = -raw_temp;
	}
	
	float temperature = raw_temp*0.0625;
	
	return temperature;
}


// ==================== 多探头(多点测温)相关 ====================
uint8_t Ds18b20_Count = 0;								//实际搜索到的探头数量
uint8_t Ds18b20_Rom[DS18B20_MAX][8];			//保存每个探头的ROM编码

/* CRC8 校验：多项式 X^8+X^5+X^4+1
 * 搜索ROM时会一口气读出8个字节，最后1字节是前7字节的CRC
 * 校验不过说明总线时序被打断了(比如中途进了中断)，这组ROM不能用
 */
static uint8_t Ds18b20_Crc8(uint8_t *data,uint8_t len)
{
	uint8_t crc=0;
	for(uint8_t i=0; i<len; i++)
	{
		uint8_t byte=data[i];
		for(uint8_t j=0; j<8; j++)
		{
			uint8_t mix=(crc ^ byte) & 0x01;
			crc >>= 1;
			if(mix)	crc ^= 0x8C;
			byte >>= 1;
		}
	}
	return crc;
}

/* 把原始读数(低字节在前)换算成摄氏度
 * 分辨率 0.0625℃，负温度用补码表示，按位取反加1还原
 */
static float Ds18b20_RawToTemp(uint8_t low,uint8_t high)
{
	int16_t raw_temp=((int16_t)high << 8) | low;
	
	if(raw_temp== -32768)	return -1;				//探头掉线时的无效值
	
	if(raw_temp & 0x8000)								//最高位为1 → 零下温度
	{
		raw_temp = ~raw_temp;
		raw_temp += 1;
		raw_temp = -raw_temp;
	}
	return raw_temp*0.0625f;
}

/* 搜索总线上的所有DS18B20 (1-Wire Search ROM 算法)
 * 原理：每个探头在每一位上先发原码、再发反码。
 *       总线上有多个探头且这一位取值不同时，就会读到0和1同时出现，
 *       程序主动挑一个方向往下走，并记下这个分叉点；
 *       一轮走完得到一组ROM，下一轮从最后一个分叉点换方向，
 *       直到没有新的分叉点，就把每颗探头都枚举出来了。
 * 返回值：搜索到的探头数量
 * 注意：整个过程不能被中断打断，最好在上电初始化阶段调用一次
 */
uint8_t Ds18b20_Search(void)
{
	uint8_t rom[8];
	uint8_t last_discrepancy=0;				//上一轮最后一个分叉点的位置
	uint8_t last_zero=0;
	uint8_t id_bit,cmp_bit,dir;
	
	Ds18b20_Count=0;
	
	if(Ds18b20_Reset()==0)	return 0;			//总线上一个器件都没有
	
	do
	{
		if(Ds18b20_Reset()==0)	break;
		Ds18b20_WriteByte(0xF0);					//SEARCH ROM 命令
		
		for(uint8_t i=0; i<8; i++)	rom[i]=0;
		last_zero=0;
		
		for(uint8_t bit=0; bit<64; bit++)
		{
			id_bit =Ds18b20_ReadBit();			//读这一位的原码
			cmp_bit=Ds18b20_ReadBit();			//读这一位的反码
			
			if(id_bit==1 && cmp_bit==1)	break;			//没有器件响应，本轮作废
			
			if(id_bit!=cmp_bit)								//只有一种取值，直接跟着走
			{
				dir=id_bit;
			}
			else															//0和1同时出现 → 分叉点
			{
				if(bit < last_discrepancy)	dir=(rom[bit>>3] >> (bit&7)) & 0x01;	//沿用上一轮的方向
				else												dir=0;										//新一轮先往0走
				if(dir==0)	last_zero=bit;						//记下本轮的最后一个分叉点
			}
			
			if(dir)	rom[bit>>3] |= (uint8_t)(1<<(bit&7));
			else		rom[bit>>3] &= ~(uint8_t)(1<<(bit&7));
			
			Ds18b20_WriteBit(dir);					//把方向写回总线，探头据此配合本轮
		}
		
		last_discrepancy=last_zero;					//下一轮从这个分叉点换方向
		
		//ROM前7字节是编码，第8字节是CRC，校验通过才保存
		if(Ds18b20_Crc8(rom,7)==rom[7] && Ds18b20_Count<DS18B20_MAX)
		{
			for(uint8_t i=0; i<8; i++)
			{
				Ds18b20_Rom[Ds18b20_Count][i]=rom[i];
			}
			Ds18b20_Count++;
		}
	}while(last_discrepancy!=0 && Ds18b20_Count<DS18B20_MAX);
	
	return Ds18b20_Count;
}

/* 让总线上所有探头同时开始一次温度转换
 * 用 SKIP ROM(0xCC)：不管挂了几颗，全部收到 CONVERT T(0x44)
 * 转换需要 750ms，这段时间留给其它任务，之后再逐个读结果
 */
void Ds18b20_StartConvert(void)
{
	if(Ds18b20_Reset()==0)	return;
	Ds18b20_WriteByte(0xCC);
	Ds18b20_WriteByte(0x44);
}

/* 按序号读取某个探头的温度
 * 用 MATCH ROM(0x55)：先发命令，再把这颗探头的8字节ROM原样发回去，
 * 只有它自己会应答，同一根总线上的其它探头保持沉默
 * 返回值：摄氏度；-1 表示没搜到或探头掉线
 */
float Ds18b20_ReadTempByIndex(uint8_t index)
{
	if(index>=Ds18b20_Count)	return -1;		//序号越界(比如只搜到1颗却要读第2颗)
	
	if(Ds18b20_Reset()==0)	return -1;				//探头掉线
	
	Ds18b20_WriteByte(0x55);							//MATCH ROM
	for(uint8_t i=0; i<8; i++)
	{
		Ds18b20_WriteByte(Ds18b20_Rom[index][i]);
	}
	
	Ds18b20_WriteByte(0xBE);							//READ SCRATCHPAD，读9字节暂存器
	uint8_t low =Ds18b20_ReadByte();			//温度低字节
	uint8_t high=Ds18b20_ReadByte();			//温度高字节
	
	return Ds18b20_RawToTemp(low,high);
}


