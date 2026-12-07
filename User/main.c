#include "debug.h"

void GPIO_Blink_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};

    // 1. Liga o clock da porta D (onde fica o pino PD4)
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD, ENABLE);

    // 2. Configura o pino PD4 como sa¨ªda Push-Pull a 30 MHz
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_4;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_30MHz;
    GPIO_Init(GPIOD, &GPIO_InitStructure);
}

int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();
    Delay_Init();

    GPIO_Blink_Init();

    while(1)
    {
        GPIO_WriteBit(GPIOD, GPIO_Pin_4, Bit_SET);   // Coloca PD4 em n¨ªvel alto (acende)
        Delay_Ms(500);                               // Espera 500 ms
        GPIO_WriteBit(GPIOD, GPIO_Pin_4, Bit_RESET); // Coloca PD4 em n¨ªvel baixo (apaga)
        Delay_Ms(500);                               // Espera 500 ms
    }
}   