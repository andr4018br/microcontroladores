#include "debug.h"

/* =========================================================================
 * CONSTANTES DE CALIBRA??O (Hardware: Vref = 3300 mV | ACS758LCB-100U)
 * ========================================================================= */
#define VREF_MV             3300    // Alimenta??o do CH32V003 na placa do avi?o (3,3 V)
#define ADC_MAX             1023    // Resolu??o de 10 bits

// Tens?o LiPo (PD2): Divisor 20k / 3.3k -> Fator = (20 + 3.3) / 3.3 = 7.0606
#define LIPO_V_NUM          233
#define LIPO_V_DEN          33

// Corrente LiPo (PD3): ACS758-100U alimentado em 3,3 V
#define ACS_VZERO_MV        396     // 0.12 * 3300 mV = 396 mV em 0 A
#define ACS_SENS_UV_PER_A   26400   // 26.4 mV/A = 26400 uV/A

// Tens?o LiFe (PA1): Divisor 330R / 270R -> Fator = (330 + 270) / 270 = 2.2222
#define LIFE_V_NUM          600
#define LIFE_V_DEN          270

// Corrente LiFe (PA2): Shunt 0.1 Ohm * Ganho (1 + 47k/3.3k = 15.2424) = 1.5242 V/A
#define LIFE_I_FACTOR_MV_A  1524

/* Buffer atualizado automaticamente pelo DMA em segundo plano:
 * [0] = PD2 (V_LiPo) | [1] = PD3 (I_LiPo) | [2] = PA1 (V_LiFe) | [3] = PA2 (I_LiFe) */
volatile u16 adc_buffer[4] = {0};

void ADC_DMA_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    ADC_InitTypeDef  ADC_InitStructure = {0};
    DMA_InitTypeDef  DMA_InitStructure = {0};

    // 1. Liga os clocks: Portas A e D, ADC1 (APB2) e DMA1 (AHB)
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOD | RCC_APB2Periph_ADC1, ENABLE);
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);
    RCC_ADCCLKConfig(RCC_PCLK2_Div8); // 48 MHz / 8 = 6 MHz

    // 2. Configura PA1 (V_LiFe) e PA2 (I_LiFe) como entrada anal車gica
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_1 | GPIO_Pin_2;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    // 3. Configura PD2 (V_LiPo) e PD3 (I_LiPo) como entrada anal車gica
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_2 | GPIO_Pin_3;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(GPIOD, &GPIO_InitStructure);

    // 4. Configura o DMA1 Canal 1 (canal fixo do ADC1 no CH32V003)
    DMA_DeInit(DMA1_Channel1);
    DMA_InitStructure.DMA_PeripheralBaseAddr = (u32)&ADC1->RDATAR;       // Registrador de dados do ADC1
    DMA_InitStructure.DMA_MemoryBaseAddr     = (u32)adc_buffer;          // Nosso vetor na RAM
    DMA_InitStructure.DMA_DIR                = DMA_DIR_PeripheralSRC;    // Perif谷rico -> Mem車ria
    DMA_InitStructure.DMA_BufferSize         = 4;                        // 4 canais
    DMA_InitStructure.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;// Endere?o do ADC 谷 fixo
    DMA_InitStructure.DMA_MemoryInc          = DMA_MemoryInc_Enable;     // Avan?a no vetor adc_buffer[0..3]
    DMA_InitStructure.DMA_PeripheralDataSize = DMA_PeripheralDataSize_HalfWord; // 16 bits
    DMA_InitStructure.DMA_MemoryDataSize     = DMA_MemoryDataSize_HalfWord;     // 16 bits
    DMA_InitStructure.DMA_Mode               = DMA_Mode_Circular;        // Reinicia no 赤ndice 0 automaticamente
    DMA_InitStructure.DMA_Priority           = DMA_Priority_High;
    DMA_InitStructure.DMA_M2M                = DMA_M2M_Disable;
    DMA_Init(DMA1_Channel1, &DMA_InitStructure);
    DMA_Cmd(DMA1_Channel1, ENABLE);

    // 5. Configura o ADC1 em modo Scan + Cont赤nuo com 4 canais
    ADC_DeInit(ADC1);
    ADC_InitStructure.ADC_Mode               = ADC_Mode_Independent;
    ADC_InitStructure.ADC_ScanConvMode       = ENABLE;                   // Varre m迆ltiplos canais
    ADC_InitStructure.ADC_ContinuousConvMode = ENABLE;                   // Converte sem parar
    ADC_InitStructure.ADC_ExternalTrigConv   = ADC_ExternalTrigConv_None;
    ADC_InitStructure.ADC_DataAlign          = ADC_DataAlign_Right;
    ADC_InitStructure.ADC_NbrOfChannel       = 4;
    ADC_Init(ADC1, &ADC_InitStructure);

    // Define a ordem exata da varredura (Ranks 1 a 4 -> adc_buffer[0..3])
    ADC_RegularChannelConfig(ADC1, ADC_Channel_3, 1, ADC_SampleTime_241Cycles); // [0] PD2: V_LiPo
    ADC_RegularChannelConfig(ADC1, ADC_Channel_4, 2, ADC_SampleTime_241Cycles); // [1] PD3: I_LiPo
    ADC_RegularChannelConfig(ADC1, ADC_Channel_1, 3, ADC_SampleTime_241Cycles); // [2] PA1: V_LiFe
    ADC_RegularChannelConfig(ADC1, ADC_Channel_0, 4, ADC_SampleTime_241Cycles); // [3] PA2: I_LiFe

    // 6. Habilita o pedido de DMA pelo ADC e liga o ADC1
    ADC_DMACmd(ADC1, ENABLE);
    ADC_Cmd(ADC1, ENABLE);

    // 7. Calibra??o obrigat車ria do ADC
    ADC_ResetCalibration(ADC1);
    while(ADC_GetResetCalibrationStatus(ADC1));
    ADC_StartCalibration(ADC1);
    while(ADC_GetCalibrationStatus(ADC1));

    // 8. Dispara a primeira convers?o (a partir daqui roda sozinho para sempre)
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);
}

int main(void)
{
    int32_t v_adc_mv;
    int32_t v_lipo_mv, i_lipo_ma, v_life_mv, i_life_ma;

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();
    Delay_Init();
    USART_Printf_Init(115200);

    ADC_DMA_Init();
    printf("Telemetria Baterias via DMA iniciada!\r\n");

    while(1)
    {
        // L那 direto da mem車ria RAM (atualizada pelo DMA em segundo plano)
        v_adc_mv  = ((int32_t)adc_buffer[0] * VREF_MV) / ADC_MAX;
        v_lipo_mv = (v_adc_mv * LIPO_V_NUM) / LIPO_V_DEN;

        v_adc_mv  = ((int32_t)adc_buffer[1] * VREF_MV) / ADC_MAX;
        if(v_adc_mv > ACS_VZERO_MV)
            i_lipo_ma = ((v_adc_mv - ACS_VZERO_MV) * 1000000LL) / ACS_SENS_UV_PER_A;
        else
            i_lipo_ma = 0;

        v_adc_mv  = ((int32_t)adc_buffer[2] * VREF_MV) / ADC_MAX;
        v_life_mv = (v_adc_mv * LIFE_V_NUM) / LIFE_V_DEN;

        v_adc_mv  = ((int32_t)adc_buffer[3] * VREF_MV) / ADC_MAX;
        i_life_ma = (v_adc_mv * 1000) / LIFE_I_FACTOR_MV_A;

        printf("LiPo: %ld.%02ld V | %ld.%02ld A   ||   LiFe: %ld.%02ld V | %ld.%02ld A\r\n",
               v_lipo_mv / 1000, (v_lipo_mv % 1000) / 10,
               i_lipo_ma / 1000, (i_lipo_ma % 1000) / 10,
               v_life_mv / 1000, (v_life_mv % 1000) / 10,
               i_life_ma / 1000, (i_life_ma % 1000) / 10);

        Delay_Ms(500);
    }
}