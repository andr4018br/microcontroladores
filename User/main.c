#include "debug.h"

/* =========================================================================
 * CONSTANTES DE CALIBRA??O (Hardware: Vref = 3300 mV | ACS758LCB-100U)
 * ========================================================================= */
#define VREF_MV             3300    // Alimenta??o do CH32V003 na placa do avi?o (3,3 V)
#define ADC_MAX             1023    // Resolu??o de 10 bits

// Tens?o LiPo (PD2): Divisor 20k / 3.3k -> Fator = (20 + 3.3) / 3.3 = 7.0606
#define LIPO_V_NUM          233     // 20.0 + 3.3 = 23.3 (x10)
#define LIPO_V_DEN          33      // 3.3 (x10)

// Corrente LiPo (PD3): ACS758-100U alimentado em 3,3 V
// (Se o ACS758 estiver em 5 V na placa, mude VZERO para 600 e SENS para 40)
#define ACS_VZERO_MV        396     // 0.12 * 3300 mV = 396 mV em 0 A
#define ACS_SENS_UV_PER_A   26400   // 26.4 mV/A = 26400 uV/A

// Tens?o LiFe (PA1): Divisor 330R / 270R -> Fator = (330 + 270) / 270 = 2.2222
#define LIFE_V_NUM          600     // 330 + 270
#define LIFE_V_DEN          270     // 270

// Corrente LiFe (PA2): Shunt 0.1 Ohm * Ganho (1 + 47k/3.3k = 15.2424) = 1.5242 V/A
#define LIFE_I_FACTOR_MV_A  1524    // 1524 mV por Ampere

void ADC_Baterias_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    ADC_InitTypeDef  ADC_InitStructure = {0};

    // 1. Liga o clock das Portas A, D e do perif谷rico ADC1
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOD | RCC_APB2Periph_ADC1, ENABLE);
    RCC_ADCCLKConfig(RCC_PCLK2_Div8); // 48 MHz / 8 = 6 MHz

    // 2. Configura PA1 (V_LiFe) e PA2 (I_LiFe) como entrada anal車gica
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_1 | GPIO_Pin_2;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    // 3. Configura PD2 (V_LiPo) e PD3 (I_LiPo) como entrada anal車gica
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_2 | GPIO_Pin_3;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(GPIOD, &GPIO_InitStructure);

    // 4. Configura o ADC1
    ADC_DeInit(ADC1);
    ADC_InitStructure.ADC_Mode = ADC_Mode_Independent;
    ADC_InitStructure.ADC_ScanConvMode = DISABLE;
    ADC_InitStructure.ADC_ContinuousConvMode = DISABLE;
    ADC_InitStructure.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;
    ADC_InitStructure.ADC_DataAlign = ADC_DataAlign_Right;
    ADC_InitStructure.ADC_NbrOfChannel = 1;
    ADC_Init(ADC1, &ADC_InitStructure);

    ADC_Cmd(ADC1, ENABLE);

    // 5. Calibra??o obrigat車ria do ADC
    ADC_ResetCalibration(ADC1);
    while(ADC_GetResetCalibrationStatus(ADC1));
    ADC_StartCalibration(ADC1);
    while(ADC_GetCalibrationStatus(ADC1));
}

/* L那 16 amostras do mesmo canal e faz a m谷dia para filtrar ru赤do el谷trico do motor/servos */
u16 Read_ADC_Filtered(u8 channel)
{
    u32 soma = 0;
    u8 i;

    ADC_RegularChannelConfig(ADC1, channel, 1, ADC_SampleTime_241Cycles);

    for(i = 0; i < 16; i++)
    {
        ADC_SoftwareStartConvCmd(ADC1, ENABLE);
        while(!ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC));
        soma += ADC_GetConversionValue(ADC1);
    }

    return (u16)(soma / 16);
}

int main(void)
{
    u16 raw_v_lipo, raw_i_lipo, raw_v_life, raw_i_life;
    int32_t v_adc_mv;
    int32_t v_lipo_mv, i_lipo_ma, v_life_mv, i_life_ma;

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();
    Delay_Init();
    USART_Printf_Init(115200);

    ADC_Baterias_Init();
    printf("Telemetria Baterias LiPo e LiFe iniciada!\r\n");

    while(1)
    {
        // --- 1. Tens?o LiPo (PD2 -> ADC_Channel_3) ---
        raw_v_lipo = Read_ADC_Filtered(ADC_Channel_3);
        v_adc_mv   = ((int32_t)raw_v_lipo * VREF_MV) / ADC_MAX;
        v_lipo_mv  = (v_adc_mv * LIPO_V_NUM) / LIPO_V_DEN;

        // --- 2. Corrente LiPo (PD3 -> ADC_Channel_4) ---
        raw_i_lipo = Read_ADC_Filtered(ADC_Channel_4);
        v_adc_mv   = ((int32_t)raw_i_lipo * VREF_MV) / ADC_MAX;
        if(v_adc_mv > ACS_VZERO_MV)
            i_lipo_ma = ((v_adc_mv - ACS_VZERO_MV) * 1000000LL) / ACS_SENS_UV_PER_A;
        else
            i_lipo_ma = 0;

        // --- 3. Tens?o LiFe (PA1 -> ADC_Channel_1) ---
        raw_v_life = Read_ADC_Filtered(ADC_Channel_1);
        v_adc_mv   = ((int32_t)raw_v_life * VREF_MV) / ADC_MAX;
        v_life_mv  = (v_adc_mv * LIFE_V_NUM) / LIFE_V_DEN;

        // --- 4. Corrente LiFe (PA2 -> ADC_Channel_0) ---
        raw_i_life = Read_ADC_Filtered(ADC_Channel_0);
        v_adc_mv   = ((int32_t)raw_i_life * VREF_MV) / ADC_MAX;
        i_life_ma  = (v_adc_mv * 1000) / LIFE_I_FACTOR_MV_A;

        // Imprime em Volts (X.XX V) e Amperes (X.XX A)
        printf("LiPo: %ld.%02ld V | %ld.%02ld A   ||   LiFe: %ld.%02ld V | %ld.%02ld A\r\n",
               v_lipo_mv / 1000, (v_lipo_mv % 1000) / 10,
               i_lipo_ma / 1000, (i_lipo_ma % 1000) / 10,
               v_life_mv / 1000, (v_life_mv % 1000) / 10,
               i_life_ma / 1000, (i_life_ma % 1000) / 10);

        Delay_Ms(500);
    }
}