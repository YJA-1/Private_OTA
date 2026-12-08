#include "bsp_My_BootLoader.h"

uint8_t rx_buffer[RX_BUFFER_COUNT][RX_BUFFER_SIZE];//三缓冲区存储数据，1块在收 + 1块待处理 + 1块正在处理
uint16_t rx_Data_Length = 0;       // 接收数据长度
uint32_t rx_Data_Total_Length = 0; // 接收数据总长度（uint32_t，避免 >64KB 溢出）
uint8_t rx_Data_Byte;              // 接收数据字节
uint32_t flash_write_offset = 0;   // flash写入偏移量（uint32_t，避免 >64KB 溢出）


// uint8_t erase_chek_flag = 0;            // 擦除标志位,0表示未擦除，1表示已擦除
uint32_t erase_page_address = 0;   // 需要擦除的页地址
uint32_t erase_End_Page = 0;       // 【修改5】本帧需要擦到的最后一页（页基址，包含）
uint8_t last_Byte_Flag = 0;        // 最后一个字节标志位
uint8_t last_Byte_Data = 0;        // 最后一个字节数据
uint16_t Half_word_Data = 0;       // 接收到后拼接的半字数据

/*中断调用的标志位*/

volatile uint8_t flash_write_without_last_flag = 0; // 写入flash时，处理上一次接收的最后一个字节和本次接收的数据标志位
volatile uint8_t flash_write_with_last_flag = 0;    // 写入flash时，处理上一次接收的最后一个字节和本次接收的数据标志位
volatile uint8_t flash_erase_flag = 0;              // 擦除flash标志位
volatile uint8_t flash_write_nohalfword_flag = 0;    // 长度凑不成整数个半字，最后一个字节暂存，下一帧再写入flash标志位
volatile uint8_t rx_frame_busy = 0;                   // 【修改7】主循环正在使用 rx_buffer[0]，此时到达的帧丢弃



void My_Bootloader_Init(void) // 初始化Bootloader
{
    flash_write_offset = 0;
    rx_Data_Total_Length = 0;
    flash_write_without_last_flag = 0;
    flash_write_with_last_flag = 0;
    flash_erase_flag = 0; 
    flash_write_nohalfword_flag = 0;
    rx_frame_busy = 0;   // 【修改7】

    /* 【修改6】开机把错误标志清一次（F1 只能逐位写 1 清除）。
     * 否则上一次运行/上一次编程留下的 PGERR、WRPRERR、EOP 会一直挂到
     * 第一次 HAL_FLASH_Program() 里，让它直接返回 HAL_ERROR。*/
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_OPTVERR); // 必须单独一行：该宏只在参数恰为 OPTVERR 时才清 OBR

    __HAL_UART_CLEAR_OREFLAG(&huart1);
    __HAL_UART_CLEAR_IDLEFLAG(&huart1);
    HAL_UARTEx_ReceiveToIdle_IT(&huart1, (uint8_t *)rx_buffer[0], RX_BUFFER_SIZE);
}


/* 【修改5】擦除判定：从本帧写入起点开始
     *   1) 目标区里只要有一页不是全 0xFF（=已经有过数据），就从这一页起到底整段擦掉；
     *   2) 写指针在本帧后会回到本帧起点，所以下次写入不会落回已擦掉的区域；
     *   3) 原写法只检查了本帧字节，本帧之后那段脏区检查不到，一帧跨页时会擦错地方。*/
void flash_erase_check(void)
{
    uint32_t start_page;
    uint32_t erase_End_Address; // 【修改5】原为 flash_erase() 的局部变量，此处要用所以在本函数声明

    if (rx_Data_Length == 0U)            // 【修改5】空帧不处理，避免下面减 1 下溢
        return;

    start_page = (APP_FLASH_ADDRESS + flash_write_offset) - ((APP_FLASH_ADDRESS + flash_write_offset) % FLASH_PAGE_SIZE);
    erase_End_Address = APP_FLASH_ADDRESS + flash_write_offset + rx_Data_Length - 1U;
    erase_End_Page = erase_End_Address - (erase_End_Address % FLASH_PAGE_SIZE); // 本帧覆盖到的最后一页

    for (uint32_t page = start_page; page <= erase_End_Page; page += FLASH_PAGE_SIZE)
    {
        for (uint32_t i = 0; i < FLASH_PAGE_SIZE; i++)
        {
            if (*(volatile uint8_t *)(page + i) != 0xFFU) // 这一页有数据
            {
                erase_page_address = page;                                          // 【修改5】从这里开始擦
                erase_End_Page = APP_FINAL_END - (APP_FINAL_END % FLASH_PAGE_SIZE); // 一直擦到 APP 末尾
                flash_erase_flag = 1;                                               // 【修改5】置擦除标志
                break;
            }
        }
        if (flash_erase_flag)
            break;
    }
}

void flash_erase(void) // 擦除flash
{
    HAL_FLASH_Unlock(); // 解锁flash
    FLASH_EraseInitTypeDef EraseInitStruct;
    uint32_t PageError = 0;
    /*【修改5】擦除范围由 flash_erase_check() 算好：erase_page_address .. erase_End_Page*/
    EraseInitStruct.TypeErase = FLASH_TYPEERASE_PAGES;
    EraseInitStruct.PageAddress = erase_page_address;                                      // 擦除页地址
    EraseInitStruct.Banks = FLASH_BANK_1;                                                  // 擦除Bank1
    EraseInitStruct.NbPages = (erase_End_Page - erase_page_address) / FLASH_PAGE_SIZE + 1; // 擦除本帧覆盖的页
    if (HAL_FLASHEx_Erase(&EraseInitStruct, &PageError) != HAL_OK)
    {
        printf("Erase fail 0x%08X err=%d\r\n", (unsigned)erase_page_address, (int)HAL_FLASH_GetError()); // 【修改6】附带错误码
        flash_erase_flag = 0; // 清除擦除完成标志位
        HAL_FLASH_Lock();
        return;
    }
    flash_erase_flag = 0; // 清除擦除完成标志位
    HAL_FLASH_Lock(); // 锁定flash
    
}

void flash_wirte_with_last(void) // 写入flash时，处理上一次接收的最后一个字节和本次接收的数据
{
    HAL_FLASH_Unlock(); // 解锁flash
    /*【修改3】原写法在 else 分支里把 rx_buffer[0][0] 和 last_Byte_Data 拼，但 i 从 0 起、
     * i==0 走的是 if 分支，于是 else 分支从 i=2 开始，rx_buffer[0][0] 反而被丢掉；
     * 而且 addr 在循环里每圈都按 flash_write_offset 重算，后一个半字写不到 +2 的位置。
     * 改为：先把 last_Byte_Data 和首字节拼写，剩余从下标 1 开始两两配对，addr 自己累加。*/
    uint32_t addr = APP_FLASH_ADDRESS + flash_write_offset; // 地址只由写入偏移量决定，每写一个半字偏移量+2

    Half_word_Data = last_Byte_Data | ((uint16_t)rx_buffer[0][0] << 8);
    if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, Half_word_Data) != HAL_OK)
    {
        printf("1Program fail 0x%08X err=%d\r\n", (unsigned)addr, (int)HAL_FLASH_GetError()); // 【修改6】附带错误码
        flash_write_with_last_flag = 0; // 清除写入flash时，处理上一次接收的最后一个字节和本次接收的数据标志位
        HAL_FLASH_Lock();
        return;
    }
    addr += 2;               // 上次残留的 1 字节 + rx_buffer[0][0]，共写入 2 字节
    flash_write_offset += 2;

    for (uint16_t i = 1; i + 1 < rx_Data_Length; i += 2) // 剩余字节两两配对
    {
        Half_word_Data = rx_buffer[0][i] | ((uint16_t)rx_buffer[0][i + 1] << 8);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, Half_word_Data) != HAL_OK)
        {
            printf("2Program fail 0x%08X err=%d\r\n", (unsigned)addr, (int)HAL_FLASH_GetError()); // 【修改6】附带错误码
            flash_write_with_last_flag = 0; // 清除写入flash时，处理上一次接收的最后一个字节和本次接收的数据标志位
            HAL_FLASH_Lock();
            return;
        }
        addr += 2;
        flash_write_offset += 2;
    }
    flash_write_with_last_flag = 0; // 清除写入flash时，处理上一次接收的最后一个字节和本次接收的数据标志位
    HAL_FLASH_Lock(); // 【修改3】原成功路径没有 Lock，Flash 会一直保持解锁
}

void flash_write_without_last(void) // 写入flash时，处理上一次接收没有多余字节的情况
{
    HAL_FLASH_Unlock(); // 解锁flash
    for (uint16_t i = 0; i + 1 < rx_Data_Length; i += 2) // 【修改4】原 i < rx_Data_Length，i=len-1 时会读到 rx[len]
    {
        uint32_t addr = APP_FLASH_ADDRESS + flash_write_offset; // 地址跟随写入偏移量
        Half_word_Data = rx_buffer[0][i] | ((uint16_t)rx_buffer[0][i + 1] << 8);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, Half_word_Data) != HAL_OK)
        {
            printf("3Program fail 0x%08X err=%d\r\n", (unsigned)addr, (int)HAL_FLASH_GetError()); // 【修改6】附带错误码
            // printf("Program fail 0x%08X CR=0x%08X SR=0x%08X\r\n", (unsigned)addr, (unsigned)FLASH->CR, (unsigned)FLASH->SR);
            flash_write_without_last_flag = 0; // 清除写入flash时，处理上一次接收没有多余字节的情况标志位
            HAL_FLASH_Lock();
            return;
        }
        flash_write_offset += 2; // 每写一个半字偏移量+2
    }
    flash_write_without_last_flag = 0; // 清除写入flash时，处理上一次接收没有多余字节的情况标志位
    HAL_FLASH_Lock(); // 锁定flash
}
    

void flash_write_nohalfword(void) // 长度凑不成整数个半字，最后一个字节暂存，下一帧再写入flash
{
    HAL_FLASH_Unlock(); // 解锁flash
    uint16_t i = 0;
    if (last_Byte_Flag) // 上次残留字节和本帧第一个字节先拼成一个半字写掉
    {
        uint32_t addr = APP_FLASH_ADDRESS + flash_write_offset;
        uint16_t Half_word_Data = last_Byte_Data | ((uint16_t)rx_buffer[0][0] << 8);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, Half_word_Data) != HAL_OK)
        {
            // printf("4Program fail 0x%08X\r\n", (unsigned)addr);
            printf("4Program fail 0x%08X CR=0x%08X SR=0x%08X err=%d\r\n", (unsigned)addr, (unsigned)FLASH->CR, (unsigned)FLASH->SR, (int)HAL_FLASH_GetError()); // 【修改6】
            flash_write_nohalfword_flag=0;
            HAL_FLASH_Lock();
            return;
        }
        flash_write_offset += 2;
        i = 1; // rx_buffer[0] 已写入
    }
    for (; i + 1 < rx_Data_Length; i += 2) // 剩余字节两两配对
    {
        uint32_t addr = APP_FLASH_ADDRESS + flash_write_offset;
        uint16_t Half_word_Data = rx_buffer[0][i] | ((uint16_t)rx_buffer[0][i + 1] << 8);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, Half_word_Data) != HAL_OK)
        {
            printf("5Program fail 0x%08X err=%d\r\n", (unsigned)addr, (int)HAL_FLASH_GetError()); // 【修改6】附带错误码
            // printf("Program fail 0x%08X CR=0x%08X SR=0x%08X\r\n", (unsigned)addr, (unsigned)FLASH->CR, (unsigned)FLASH->SR);
            flash_write_nohalfword_flag=0;
            HAL_FLASH_Lock();
            return;
        }
        flash_write_offset += 2;
    }
    if (rx_Data_Length > 0) // 最后一个字节留到下一帧，和下一帧首字节配对
    {
        last_Byte_Data = rx_buffer[0][rx_Data_Length - 1];   
        last_Byte_Flag=1;
    }
    HAL_FLASH_Lock(); // 锁定flash
    flash_write_nohalfword_flag = 0; // 清除长度凑不成整数个半字，最后一个字节暂存，下一帧再写入flash标志位
}

void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    if (huart->Instance == USART1)
    {
        /*【修改7】上一帧还没被主循环处理完（标志位还在），就丢弃本帧，
         * 否则中断里的 rx_Data_Length 会被下一帧改掉，主循环用错误长度去写 Flash。*/
        if ((flash_write_with_last_flag || flash_write_without_last_flag ||
             flash_write_nohalfword_flag || flash_erase_flag))
        {
            __HAL_UART_CLEAR_OREFLAG(&huart1);
            __HAL_UART_CLEAR_IDLEFLAG(&huart1);
            HAL_UARTEx_ReceiveToIdle_IT(&huart1, (uint8_t *)rx_buffer[0], RX_BUFFER_SIZE);
            return;
        }

        rx_Data_Length = Size;
        rx_Data_Total_Length += Size;

        /*遍历接收到的数据判断当前页是否需要擦除
         * 注意：这里必须用 flash_write_offset（实际写入位置），
         *       不能用 rx_Data_offset —— 那个变量在本帧一开始就加上了 Size，
         *       用它算出来的页是"下一帧"的页，会擦错地方。*/
        
        /*判断是否需要擦除当前页flash*/
        // if (erase_chek_flag)
        // {
        //     erase_chek_flag = 0; // 清除擦除标志位
        // }
        flash_erase_check(); // 检查当前页是否需要擦除，如果需要擦除则设置擦除标志位和擦除页地址
        /*写入flash*/

        if ((last_Byte_Flag + rx_Data_Length) % 2 == 0) // 如果接收数据长度加上最后一个字节标志位为偶数，则直接写入flash
        {
            if (last_Byte_Flag) // 上一次接收的最后一个字节需要写入flash
            {
                flash_write_with_last_flag = 1; // 设置写入flash时，处理上一次接收的最后一个字节和本次接收的数据标志位
            }
            else // 上一次接收没有多余字节
            {
                flash_write_without_last_flag = 1; // 设置写入flash时，处理上一次接收没有多余字节的情况标志位
            }
            last_Byte_Flag = 0; // 清除最后一个字节标志位
        }
        else // 长度凑不成整数个半字，最后一个字节暂存，下一帧再写入flash
        {
            flash_write_nohalfword_flag = 1; // 设置长度凑不成整数个半字，最后一个字节暂存，下一帧再写入flash标志位
            last_Byte_Flag = 1;
        }

        memset(rx_buffer[0],0,RX_BUFFER_SIZE);
        __HAL_UART_CLEAR_OREFLAG(&huart1);                                          // 清除溢出标志位
        __HAL_UART_CLEAR_IDLEFLAG(&huart1);                                         // 清除空闲标志位
        HAL_UARTEx_ReceiveToIdle_IT(&huart1, (uint8_t *)rx_buffer[0], RX_BUFFER_SIZE); // 重新开启接收中断
    }
}

int fputc(int ch, FILE *f) // 重定向printf函数到串口
{
    /*【修改8】不再阻塞等待：只等 TXE 就写 DR，不再带 100ms 超时。
     * 原写法每发一个字符都调一次 HAL_UART_Transmit，与 TIM2 打印、Flash 擦写互相拖慢，
     * 易出现整行丢失/重复。*/
    uint32_t t = 0;
    while ((USART1->SR & USART_SR_TXE) == 0U)
    {
        if (++t > 10000U) // 防死等的保险（串口异常时不让程序卡死）
            break;
    }
    USART1->DR = (uint8_t)ch;
    return ch;
}

void My_Bootloader_JumpToApp(void) // 跳转到应用程序
{
    typedef void (*pFunction)(void);
    uint32_t app_stack = *(volatile uint32_t *)APP_FLASH_ADDRESS;               // 获取应用程序的栈顶地址
    uint32_t app_reset_handler = *(volatile uint32_t *)(APP_FLASH_ADDRESS + 4); // 获取应用程序的复位中断向量地址
    if ((app_stack & 0xffff0000) != Stack_Start_Address)                        // 判断栈顶地址是否在SRAM范围内
    {
        printf("App stack address error: 0x%08X\r\n", (unsigned)app_stack);
        return;
    }
    if (app_reset_handler < APP_FLASH_ADDRESS || app_reset_handler > APP_FLASH_END_ADDRESS) // 判断复位中断向量地址是否在应用程序范围内
    {
        printf("App reset handler address error: 0x%08X\r\n", (unsigned)app_reset_handler);
        return;
    }

    // 注销bootloder程序
    // 关闭所有中断
    __disable_irq();
    // 关闭HAL库外设
    HAL_DeInit();
    // 设置栈顶指针
    __set_MSP(app_stack);
    // 重定向中断向量表到应用程序
    SCB->VTOR = APP_FLASH_ADDRESS;
    // 跳转到应用程序的复位中断向量
    void (*app_reset_handler_func)(void) = (void (*)(void))app_reset_handler; // 定义函数指针
    app_reset_handler_func();
}


void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance != USART1) return;
    __HAL_UART_CLEAR_OREFLAG(huart);            /* 清 ORE，否则会立刻再进一次 */
    if (huart->RxState == HAL_UART_STATE_READY) /* HAL 在 blocking error 里已置 READY */
    {
        HAL_UARTEx_ReceiveToIdle_IT(huart, (uint8_t *)rx_buffer[0], RX_BUFFER_SIZE);
    }
}
