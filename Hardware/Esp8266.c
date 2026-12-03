#include "stm32f10x.h"                  // Device header
#include "Serial.h"                     // 串口驱动
#include "Delay.h"                      // 延时函数
#include "OLED.h"                       // OLED显示
#include <string.h>                     // 字符串处理库
#include "Esp8266.h"                    // 自己的头文件

// ==================== 全局标志位定义 ====================
uint8_t Esp8266_Init_Success = 0; // ESP8266基础网络(WiFi)初始化成功标志位
uint8_t Mqtt_Init_Success = 0;    // MQTT协议初始化成功标志位
uint8_t Mqtt_Publish_Fail = 0;    // 连续上报失败次数(成功一次就清零，用来判断是不是掉线了)
uint16_t Esp_RxMark_Pos = 0;      // "已经处理到哪了"的标记，等应答时只从这之后找，见 Esp_RxMark()

/*
 * 函数功能：记下当前串口收到的长度，作为"分界线"
 * 说明：
 *   以前每发一条 AT 指令前都把串口缓存整个清空(memset)，图省事，
 *   但那样做的副作用是：正在发送数据的那一秒里，云端下发的指令会被直接抹掉，
 *   手机 app 那边就一直等到超时，提示"下发失败"。
 *   现在改成：只记住当前位置，等应答时从这之后开始找，旧数据一概不动，
 *   新收到的指令就能完整地留在缓存里等主循环去处理。
 */
void Esp_RxMark(void)
{
	Esp_RxMark_Pos = USART1_RX_LEN;
}

/*
 * 函数功能：彻底清空接收缓存(连分界标记一起归零)
 * 说明：只有在"确认缓存里没有待处理指令"的时候才调用，别乱用。
 */
void Esp_RxClear(void)
{
	USART1_RX_LEN = 0;
	Esp_RxMark_Pos = 0;
	memset(USART1_RX_BUF, 0, sizeof(USART1_RX_BUF));
}
uint8_t Mqtt_Scan_Falg = 0;       // 扫描到有效云端数据的标志位 (1: 收到了需要的数据)

char Usart1_Rx_Tmep[1024];        // 串口数据镜像缓存，用于存放从 USART1_RX_BUF 复制过来的完整指令(双缓存机制)

/* 
 * 函数功能：ESP8266 基础初始化 (AT测试、软复位、开启STA、连接WiFi)
 */
void Esp8266_Init(void)
{
	Serial_Init(2); // 初始化串口2 (用于在电脑串口助手打印调试信息)
	Serial_Init(1); // 初始化串口1 (用于与ESP8266通信)
	OLED_Init();
	
	Delay_ms(500); // 等待模块上电稳定
	
	/* 1. 发送两次 AT 指令，测试模块是否在线 */
	for(uint8_t i=0; i<=1; i++)	
	{
		Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
		Serial_SendString(1,"AT\r\n");
		Serial_SendString(2,"AT测试:\r\n");
	}
	
	// 等待模块返回 "OK"
	if(Esp_WaitReap("OK",6000))
	{
		Serial_SendString(2,"AT测试正常\r\n");
	}
	else
	{
		Serial_SendString(2,"AT测试失败\r\n");
		OLED_Clear();
		OLED_ShowString(0,0,"AT-ERROR",OLED_8X16);
		OLED_Update();
		Delay_ms(500);
		return; // 测试失败直接退出
	}
	
	/* 2. 模块软复位 */
	Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
	Serial_SendString(1,"AT+RST\r\n");
	Serial_SendString(2,"模块复位\r\n");
	Delay_ms(1000); // 复位需要较长时间，延时等待重启
	
	/* 3. 开启 STA 模式 (作为客户端连接路由器) */
	Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
	Serial_SendString(1,"AT+CWMODE=1\r\n");
	Serial_SendString(2,"开启STA模式\r\n");
	Delay_ms(500);
	
	/* 4. 连接指定的 WiFi 热点 */
	Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
	Serial_SendString(1,"AT+CWJAP=\""WIFI_NAME"\",\""WIFI_PASS"\"\r\n");
	Serial_SendString(2,"连接WIFI\r\n");
	
	uint8_t conn_flag=0;
	uint8_t ip_flag=0;
	uint32_t start_time=0;
	
	// 等待10秒，轮询检查是否连接成功
	while(start_time<10000)	
	{
		if(strstr(USART1_RX_BUF,"WIFI CONNECTED")!=NULL)	conn_flag=1; // 连上了热点
		if(strstr(USART1_RX_BUF,"WIFI GOT IP")!=NULL)	ip_flag=1;       // 分配到了IP
		if(conn_flag && ip_flag) break; // 都成功则提前退出轮询
		Delay_ms(10);
		start_time+=10;
	}
	
	Serial_SendString(2,USART1_RX_BUF); // 打印过程日志
	
	if(conn_flag && ip_flag)
	{
		Serial_SendString(2,"连接WIFI成功\r\n");
	}
	else
	{
		Serial_SendString(2,"连接WIFI失败\r\n");
		OLED_Clear();
		OLED_ShowString(0,0,"WIFI-ERROR",OLED_8X16);
		OLED_Update();
		Delay_ms(500);
		return;
	}
	
	OLED_Clear();
	OLED_ShowString(0,0,"esp-01s-Sucess",OLED_8X16);
	OLED_Update();
	Esp8266_Init_Success=1; // 标记基础网络初始化成功
}

/* 
 * 函数功能：MQTT 协议初始化，配置并连接 OneNET 平台
 */
void Mqtt_Init(void)
{
	/* 1. 设置 MQTT 用户属性 (ClientID, Username, Password) */
	Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
	Serial_SendString(1,"AT+MQTTUSERCFG=0\r\n"); // 先强制断开之前的连接，防止冲突
	Serial_SendString(2,"已主动断开服务器连接\r\n");
	
	Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
	// 填入 OneNET 的三元组信息 (设备名、产品ID、鉴权Token)
	Serial_SendString(1,"AT+MQTTUSERCFG=0,1,\""OneNetUseName_Id"\",\""OneNetProject_Id"\",\""OneNetToken"\",0,0,\"\"\r\n");
	Serial_SendString(2,"设置用户属性\r\n");
	
	if(Esp_WaitReap("OK",6000))
	{
		Serial_SendString(2,"设置用户属性正常\r\n");
	}
	else
	{
		Serial_SendString(2,"设置用户属性失败\r\n");
		OLED_Clear();
		OLED_ShowString(0,0,"SET-USERATTRIB-ERROR",OLED_8X16);
		OLED_Update();
		Delay_ms(500);
		return;
	}
	
	/* 2. 连接 OneNET MQTT 服务器 */
	Delay_ms(2000);
	Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
	// 服务器地址 mqtts.heclouds.com，端口 1883，最后一个 1 表示开启 Clean Session
	Serial_SendString(1,"AT+MQTTCONN=0,\"mqtts.heclouds.com\",1883,1\r\n");
	Serial_SendString(2,"连接OneNET服务器\r\n");
	
	if(Esp_WaitReap("OK",6000))
	{
		Serial_SendString(2,"连接OneNET服务器正常\r\n");
	}
	else
	{
		Serial_SendString(2,"连接OneNET服务器失败\r\n");
		OLED_Clear();
		OLED_ShowString(0,0,"LINK-ONENET-ERROR",OLED_8X16);
		OLED_Update();
		Delay_ms(500);
		return;
	}
	
	/* 3. 订阅主题 */
	// 3.1 订阅属性上报的回复主题 (用来判断平台有没有收到我们发的数据)
	Delay_ms(1000);
	Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
	Serial_SendString(1,"AT+MQTTSUB=0,\"$sys/"OneNetProject_Id"/"OneNetUseName_Id"/thing/property/post/reply\",0\r\n");
	Serial_SendString(2,"订阅设备属性上报主题\r\n");
	if(Esp_WaitReap("OK",6000))
	{
		Serial_SendString(2,"订阅成功\r\n");
	}
	else
	{
		Serial_SendString(2,"订阅失败\r\n");
		OLED_Clear();
		OLED_ShowString(0,0,"SUBSCRIBE-ATTRIB-ERROR",OLED_8X16);
		OLED_Update();
		Delay_ms(500);
		return;
	}
	
	// 3.2 订阅平台下发控制指令的主题
	Delay_ms(1000);
	Esp_RxClear();	//清空接收缓存(连分界标记一起归零)
	// 最后一个参数 1 代表 QoS 1，保证指令一定能收到，不会因为网络差丢包
	Serial_SendString(1,"AT+MQTTSUB=0,\"$sys/"OneNetProject_Id"/"OneNetUseName_Id"/thing/property/set\",1\r\n");
	Serial_SendString(2,"订阅设备设置主题\r\n");
	if(Esp_WaitReap("OK",6000))
	{
		Serial_SendString(2,"订阅成功\r\n");
	}
	else
	{
		Serial_SendString(2,"订阅失败\r\n");
		OLED_Clear();
		OLED_ShowString(0,0,"SUBSCRIBE-SET-ERROR",OLED_8X16);
		OLED_Update();
		Delay_ms(500);
		return;
	}
	
	OLED_Clear();
	OLED_ShowString(0,0,"MQTT-sucess",OLED_8X16);
	OLED_Update();
	Mqtt_Init_Success=1; // 标记 MQTT 初始化成功
	Mqtt_Publish_Fail=0; // 刚连上，失败计数归零(否则重连后会被"连续失败"的门槛一直挡住)
	Delay_ms(2000);
}

/* 
 * 函数功能：向 OneNET 平台上报数据 (属性上报)
 * 参数说明：
 *   id：属性标识符 (如 "temp")
 *   type：数据类型 (FLOAT, INT, BOOL, STRING)
 *   vlaue：数值 (浮点型)
 *   str_value：字符串值 (用于字符串类型)
 */
void Mqtt_Publish_Data(char *id,uint8_t type,float vlaue,char *str_value)
{
	char value[48]; // 只装"值"这一段，最后再统一拼成整条报文
	char data[128]; // 存放组装好的 JSON 数据体
	// 报文序号：每条上报都用不同的 id。
	// 原来 8 条报文全写死 "123456"，平台可能把它当成重复消息丢掉，
	// 表现就是"数据时有时无"。这里用一个自增计数器，保证每条都不一样。
	static uint16_t msg_id = 0;
	
	// 1. 根据不同的数据类型，先生成"值"这一段
	if(type==FLOAT)
	{
		snprintf(value,sizeof(value),"%.1f",vlaue);
	}
	else if(type==INT)
	{
		snprintf(value,sizeof(value),"%d",(int)vlaue);
	}
	else if(type==BOOL)
	{	
		snprintf(value,sizeof(value),"%s",(vlaue==1)?"true":"false");
	}
	else if(type==STRING)
	{
		snprintf(value,sizeof(value),"\"%s\"",str_value); // 字符串要多带一对引号
	}
	else
	{
		return; // 类型错误直接返回
	}
	
	// 2. 拼成 OneNET 要求的 JSON 格式(属性名 + 值)
	msg_id++;
	snprintf(data,sizeof(data),"{\"id\":\"%u\",\"params\":{\"%s\":{\"value\":%s}}}",(unsigned int)msg_id,id,value);
	
	uint16_t data_len = strlen(data);
	char at_cmd[128];
	// 拼接发布数据的 AT 指令 (AT+MQTTPUBRAW=连接号,主题,长度,0,0)
	snprintf(at_cmd, sizeof(at_cmd), "AT+MQTTPUBRAW=0,\"$sys/"OneNetProject_Id"/"OneNetUseName_Id"/thing/property/post\",%d,0,0\r\n", data_len);
	
	// 已经连续失败 3 次了，说明模块/网络已经断了，这一轮剩下的属性就别再一条条白等了
	// (每条要等 1~2 秒，8 条就是十几秒，这期间手机 app 下发指令必然超时)
	if(Mqtt_Publish_Fail >= 3) return;
	
	// 【关键】不要清空串口缓存！只记一个"分界线"。
	// 老写法整块 memset 会把这一秒内云端新下发的指令一起抹掉，
	// 手机 app 等不到 set_reply 就提示"下发失败"，后面才补的写法为什么老失败也是这个原因。
	Esp_RxMark();
	Serial_SendString(1,at_cmd);
	
	// 等待模块返回 ">" 提示符(正常几十毫秒就回，1秒还没回基本就是掉线了)
	if(Esp_WaitReap(">",1000))
	{
		// 收到 > 后直接发送数据，【绝对不要在这里 memset】，否则会吞掉云端新下发的指令！
		Serial_SendString(1,data);
		
		// 等待模块返回 "OK"
		if(Esp_WaitReap("OK",2000))
		{
			Serial_SendString(2,"发送数据成功\r\n");
			Mqtt_Publish_Fail=0; // 成功一次就把失败计数清零
		}
		else
		{
			Serial_SendString(2,"发送数据失败\r\n");
			Mqtt_Publish_Fail++; // 记一次失败，主循环连续失败3次就判定掉线
		}
	}
	else
	{
		Serial_SendString(2,"准备发送数据失败\r\n");
		Mqtt_Publish_Fail++;     // 连 ">" 都等不到，模块大概已经掉线了
		
		// 补救：模块这时可能还停在"等你发数据"的状态，
		// 如果不把它踢出来，后面每条 AT 指令都会被它当成数据吞掉，
		// 表现就是"所有指令全部失效"。补一个回车，ESP-AT 收到空行就取消这次发送。
		Serial_SendString(1,"\r\n");
	}
	// 【注意】：函数结尾同样不清缓存，把缓冲区的处理权交给主循环的扫描函数！
}

/* 
 * 函数功能：一次性上报一整包 JSON 数据(多个属性合并在一条报文里)
 * 参数说明：
 *   json：已经按 OneNET 物模型格式拼好的 JSON 字符串
 * 
 * 为什么不用 Mqtt_Publish_Data？
 *   Mqtt_Publish_Data 一次只能发一个属性，8 个属性就要发 8 条报文，
 *   既慢又容易把 ESP8266 的发送缓冲塞满。
 *   这里把整包数据直接塞进一条属性上报报文，只走一次 AT+MQTTPUBRAW。
 */
void Mqtt_Publish_Json(char *json)
{
	uint16_t data_len = strlen(json);
	char at_cmd[128];
	
	// 拼接发布数据的 AT 指令 (AT+MQTTPUBRAW=连接号,主题,长度,0,0)
	snprintf(at_cmd, sizeof(at_cmd), "AT+MQTTPUBRAW=0,\"$sys/"OneNetProject_Id"/"OneNetUseName_Id"/thing/property/post\",%d,0,0\r\n", data_len);
	
	// 同样只记分界线，不清缓存(清缓存会把云端刚下发的指令抹掉)
	Esp_RxMark();
	Serial_SendString(1,at_cmd);
	
	// 等待模块返回 ">" 提示符
	if(Esp_WaitReap(">",1000))
	{
		// 收到 > 后直接发送数据，【绝对不要在这里 memset】，否则会吞掉云端新下发的指令！
		Serial_SendString(1,json);
		
		// 等待模块返回 "OK"
		if(Esp_WaitReap("OK",2000))
		{
			Serial_SendString(2,"上报成功\r\n");
		}
		else
		{
			Serial_SendString(2,"上报失败\r\n");
		}
	}
	else
	{
		Serial_SendString(2,"上报准备失败\r\n");
		Serial_SendString(1,"\r\n");		// 同上：把模块从"等数据"状态里踢出来
	}
	// 【注意】：函数结尾同样不加 memset，把缓冲区的处理权交给主循环的扫描函数！
}

/* 
 * 函数功能：双缓存扫描机制。
 * 检查串口原始缓存 USART1_RX_BUF 中是否包含目标字符串(如 "LED")，
 * 如果包含，则将其复制到全局镜像数组 Usart1_Rx_Tmep 中，并清空原始缓存。
 * 作用：防止在处理数据时，ESP8266 收到新的数据把旧数据覆盖掉。
 */
void Mqtt_Sacn_Data(char *id)
{
	if(strstr(USART1_RX_BUF,id)!=NULL) // 在当前串口缓存中找到了目标标识符
	{
		Delay_ms(30); // 延时一小会，等整包数据完全接收完
		Mqtt_Scan_Falg=1; // 标记已扫描到数据
		
		// 把串口缓存区的数据复制到全局镜像数组中
		memset(Usart1_Rx_Tmep,0,sizeof(Usart1_Rx_Tmep));
		strcpy(Usart1_Rx_Tmep,USART1_RX_BUF);
		
		// 清空原来的串口缓存区，准备接收下一次数据(连分界标记一起归零)
		Esp_RxClear();
	}
}

/* 
 * 函数功能：解析镜像数组中的数据，判断是 "on" 还是 "off"
 * 返回值：1代表"on"，2代表"off"，0代表没找到
 */
uint8_t Mqtt_Get_Data(char *data1,char *data2)
{
	if(Mqtt_Scan_Falg==1) // 确认之前扫描到了数据
	{
		Mqtt_Scan_Falg=0; // 清除扫描标志
		uint8_t data=0;
		
		Serial_SendString(2,"成功接收到数据\r\n");
		Serial_SendString(2,Usart1_Rx_Tmep); // 打印出来看看具体内容
		
		if(strstr(Usart1_Rx_Tmep,data1)!=NULL) // 找到了 "on"
		{
			data=1;
		}
		else if(strstr(Usart1_Rx_Tmep,data2)!=NULL) // 找到了 "off"
		{
			data=2;
		}
		return data;
	}
	return 0;
}

/* 
 * 函数功能：抓取一条包含指定属性名的新报文(推荐用这个代替 Mqtt_Sacn_Data)
 * 参数：
 *   key：属性名，如 "\"relay\""、 "\"fan\""、 "\"LED\""
 * 返回值：1 抓到新报文(内容在 Usart1_Rx_Tmep 里)，0 没有新报文
 * 
 * 【为什么要包一层】
 *   Mqtt_Sacn_Data 只有在"找到关键字"时才会刷新镜像缓存 Usart1_Rx_Tmep，
 *   找不到的时候镜像里还是上一条旧报文。主循环里同一个属性会被反复检查，
 *   如果不清空镜像，就会把同一条指令重复执行无数次(继电器不停地通断、云端被刷屏)。
 *   所以每次检查前先清空镜像和扫描标志，保证"解析到的就是这一次收到的"。
 */
uint8_t Mqtt_Get_Msg(char *key)
{
	// 0. 串口这半天什么都没收到，直接返回(主循环一圈会调很多次，省点时间)
	if(USART1_RX_LEN == 0) return 0;
	
	// 1. 先清掉上一次的镜像内容和扫描标志
	memset(Usart1_Rx_Tmep,0,sizeof(Usart1_Rx_Tmep));
	Mqtt_Scan_Falg=0;
	
	// 2. 再从串口原始缓存里扫描
	Mqtt_Sacn_Data(key);
	
	// 3. 安全兜底：AT 的应答("OK"、">")、以及平台对我们上报的回复(+MQTTSUBRECV...{"code":200})
	//    都会堆在 USART1_RX_BUF 里，跑久了一定会把 1024 字节的缓存塞满，
	//    真正下发的指令就被挤掉了。所以：没扫到指令、缓存过半、且里面没有待处理的下发指令，就清掉。
	//    【注意】不要用"有没有 '{'"来判断 —— 平台回复里全带 '{'，一判断就永远清不掉。
	if(Mqtt_Scan_Falg==0 && USART1_RX_LEN>600 && strstr(USART1_RX_BUF,"/property/set")==NULL)
	{
		Esp_RxClear();
	}
	
	return Mqtt_Scan_Falg;
}

/* 
 * 函数功能：轮询检测串口缓存中是否出现了指定的字符串 (带有超时机制)
 * 参数：
 *   wait_str：要查找的目标字符串 (如 "OK", ">")
 *   timeout_ms：超时时间(毫秒)
 * 返回值：1代表找到了，0代表超时没找到
 */
uint8_t Esp_WaitReap(char *wait_str,uint16_t timeout_ms)
{
	uint32_t start=0;
	char *p;
	while(start<timeout_ms)
	{
		// 只从 Esp_RxMark() 记下的位置往后找，避免把上一条指令的 "OK"/">" 当成这次的
		// 【注意】这里必须是 <= ：刚记完分界线时"标记 == 当前长度"，
		// 如果写成 < ，就会退回"从头找"，立刻命中上一次残留的 "OK"/">"，
		// 于是数据还没真正发出去就以为发完了 —— 整条 AT 链路会错位，后面的指令全部失效。
		p = (Esp_RxMark_Pos <= USART1_RX_LEN) ? (USART1_RX_BUF + Esp_RxMark_Pos) : USART1_RX_BUF;
		if(strstr(p,wait_str)!=NULL)
		{
			return 1; // 找到了，立即返回成功
		}
		Delay_ms(1); // 没找到就等1毫秒再找
		start++;
	}
	return 0; // 超时退出，返回失败
}

/* 
 * 函数功能：从云端下发的指令中，精准提取出唯一的 "id"
 * 【核心修复】：因为缓冲区里可能混有 "123456" (上报回复) 和 "86" (下发指令)。
 * 如果从头找，会抓到 123456，导致云端超时。必须找靠近 "LED" 的那个 id！
 */
uint8_t Esp_Get_MsgId(char *src_buf, char *id_buf, uint16_t buf_size)
{
    char *limit = strstr(src_buf, "params");   // 1. 只在 "params" 之前找 id(下发报文的 id 一定在它前面)
    char *p = src_buf;
    char *q;
    char *v;
    char *id_pos = NULL;
    uint16_t i = 0;

    // 2. 找 "id" 字段。平台下发的可能是 "id":"86"、也可能是 "id":86；
    //    有的模块还会把整包 JSON 的引号转义成 \"id\":\"86\"，
    //    所以这里不写死格式：找到 "id" 之后把反斜杠/引号/空格/冒号都跳过，能对上冒号才算。
    while ((p = strstr(p, "id")) != NULL && (limit == NULL || p < limit)) {
        q = p + 2;
        while (*q == '\\' || *q == '"' || *q == ' ' || *q == '\t') q++;
        if (*q == ':') id_pos = p;             // "id" 后面是冒号 → 这就是 id 字段
        p = q;
    }
    if (id_pos == NULL) return 0;

    // 3. 取冒号后面、引号/反斜杠/逗号/花括号之前的内容
    v = strchr(id_pos, ':');
    if (v == NULL) return 0;
    v++;
    while (*v == ' ' || *v == '\t' || *v == '\\' || *v == '"') v++;

    while (*v != '\0' && *v != '\\' && *v != '"' && *v != ',' && *v != '}' && *v != ' ' && i < buf_size - 1)
    {
        id_buf[i++] = *v++;
    }
    id_buf[i] = '\0';

    return (i > 0) ? 1 : 0;                   // 取到了才算成功
}

/* 
 * 函数功能：向 OneNET 发送属性设置应答 (set_reply)
 * 参数：msg_id - 平台下发的唯一id
 * 作用：解决云端 "设备响应超时(10411)" 的核心函数
 */
void Mqtt_Publish_SetReply(char *msg_id)
{
    char reply[100];
    // 构造 OneNET 要求的应答报文格式 (msg 必须是 "user_succ")
    snprintf(reply, sizeof(reply), "{\"id\":\"%s\",\"code\":200,\"msg\":\"user_succ\"}", msg_id);
    
    uint16_t data_len = strlen(reply);
    char at_cmd[150];
    // 拼装发布到 set_reply 主题的 AT 指令
    snprintf(at_cmd, sizeof(at_cmd),
             "AT+MQTTPUBRAW=0,\"$sys/"OneNetProject_Id"/"OneNetUseName_Id"/thing/property/set_reply\",%d,0,0\r\n",
             data_len);
    
    // 1. 只记分界线，不清缓存 —— 回执之后缓存里可能还有别的指令要处理
    Esp_RxMark();
        
    Serial_SendString(1, at_cmd);
    
    // 等待 > 提示符(回执要快，手机app等不了太久)
    if (!Esp_WaitReap(">", 1000)) 
    {
        Serial_SendString(2, "set_reply发送失败: 未收到 >\r\n");
        Serial_SendString(1, "\r\n");		// 把模块从"等数据"状态里踢出来，否则后面的指令全废
        return;
    }
    
    // 2. 收到 > 后，直接发送数据，【绝对不要 memset】！！！
    Serial_SendString(1, reply);
    
    // 等待发送完成
    if (Esp_WaitReap("OK", 2000)) 
    {
        Serial_SendString(2, "set_reply发送成功\r\n");
    } 
    else 
    {
        Serial_SendString(2, "set_reply发送失败: 未收到OK\r\n");
    }
    // 3. 函数结束，保持 USART1_RX_BUF 里的数据，让主循环去处理新指令
}
