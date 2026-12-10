#include "debug.h"
#include <string.h>

/* =========================================================================
 * 1. CONSTANTES DE CALIBRA??O E CONTROLE (VDD = 5,0 V / ADC 10 bits)
 * ========================================================================= */
#define VREF_MV             5000    // Alimenta??o do CH32V003 em 5,0 V
#define ADC_MAX             1023    // Resolu??o de 10 bits (0 a 1023)

// Tens?o LiPo (PD2): Divisor 20k / 3.3k (mede at¨¦ 35,30 V)
#define LIPO_V_NUM          233
#define LIPO_V_DEN          33

// Corrente LiPo (PD3): ACS758LCB-100U alimentado em 5,0 V
#define ACS_VZERO_MV        600     // 12% de 5000 mV = 600 mV em 0 A
#define ACS_SENS_UV_PER_A   40000   // 40,0 mV/A = 40000 uV/A

// Tens?o LiFe (PA1): Divisor 330R / 270R (mede at¨¦ 11,11 V)
#define LIFE_V_NUM          600
#define LIFE_V_DEN          270

// Corrente LiFe (PA2): Shunt 0.1 Ohm + LM358 (ganho 15,24x)
#define LIFE_I_FACTOR_MV_A  1524

// Controle de coleta e grava??o SD
#define INTERVALO_MS        5       // Intervalo alvo entre amostras (~200 Hz)
#define PRINT_CADA_N        100     // Imprime resumo na serial a cada 100 amostras (~500 ms)
#define SD_SETOR_INICIAL    100     // Setor inicial no cart?o dedicado

#define SD_CS_LOW()         GPIO_ResetBits(GPIOC, GPIO_Pin_1)
#define SD_CS_HIGH()        GPIO_SetBits(GPIOC, GPIO_Pin_1)

/* Pacote alinhado de 16 bytes (32 pacotes = 512 bytes = 1 setor f¨ªsico SD) */
typedef struct __attribute__((packed)) {
    u16     magic;          // 0xAA55 (assinatura de sincronismo)
    u16     v_life_mv;      // Tens?o LiFe em mV
    u32     timestamp_ms;   // Tempo decorrido desde o boot em ms
    int32_t v_lipo_mv;      // Tens?o LiPo em mV
    int16_t i_lipo_ca;      // Corrente LiPo em cent¨¦simos de Ampere (ex: 1525 = 15,25 A)
    u16     i_life_ma;      // Corrente LiFe em mA
} TelemetriaPacote_t;

volatile u16 adc_buffer[4] = {0};
volatile u32 sys_millis = 0;        // Contador de tempo real (1 ms por tick)

u8 sd_sector_buf[512];              // Buffer ¨²nico de 1 setor SD (512 bytes)
u8 sd_is_sdhc = 0;                  // 1 = SDHC/SDXC (por bloco), 0 = SDSC (por byte)
int32_t life_izero_mv = 0;          // Offset do LM358 medido no boot

/* =========================================================================
 * 2. BASE DE TEMPO (SYSTICK A CADA 1 ms)
 * ========================================================================= */
void SysTick_Timebase_Init(void)
{
    SysTick->SR   = 0;
    SysTick->CMP  = (SystemCoreClock / 1000) - 1; // 48.000 ciclos = 1 ms @ 48 MHz
    SysTick->CNT  = 0;
    SysTick->CTLR = 0xF; // Habilita SysTick, interrup??o, HCLK e auto-reload
    NVIC_EnableIRQ(SysTicK_IRQn);
}

void SysTick_Handler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void SysTick_Handler(void)
{
    SysTick->SR = 0;
    sys_millis++;
}

/* =========================================================================
 * 3. ADC1 + DMA1 (4 CANAIS EM MODO CIRCULAR)
 * ========================================================================= */
void ADC_DMA_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    ADC_InitTypeDef  ADC_InitStructure = {0};
    DMA_InitTypeDef  DMA_InitStructure = {0};

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOD | RCC_APB2Periph_ADC1, ENABLE);
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);
    RCC_ADCCLKConfig(RCC_PCLK2_Div8);

    GPIO_InitStructure.GPIO_Pin  = GPIO_Pin_1 | GPIO_Pin_2;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin  = GPIO_Pin_2 | GPIO_Pin_3;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(GPIOD, &GPIO_InitStructure);

    DMA_DeInit(DMA1_Channel1);
    DMA_InitStructure.DMA_PeripheralBaseAddr = (u32)&ADC1->RDATAR;
    DMA_InitStructure.DMA_MemoryBaseAddr     = (u32)adc_buffer;
    DMA_InitStructure.DMA_DIR                = DMA_DIR_PeripheralSRC;
    DMA_InitStructure.DMA_BufferSize         = 4;
    DMA_InitStructure.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;
    DMA_InitStructure.DMA_MemoryInc          = DMA_MemoryInc_Enable;
    DMA_InitStructure.DMA_PeripheralDataSize = DMA_PeripheralDataSize_HalfWord;
    DMA_InitStructure.DMA_MemoryDataSize     = DMA_MemoryDataSize_HalfWord;
    DMA_InitStructure.DMA_Mode               = DMA_Mode_Circular;
    DMA_InitStructure.DMA_Priority           = DMA_Priority_High;
    DMA_InitStructure.DMA_M2M                = DMA_M2M_Disable;
    DMA_Init(DMA1_Channel1, &DMA_InitStructure);
    DMA_Cmd(DMA1_Channel1, ENABLE);

    ADC_DeInit(ADC1);
    ADC_InitStructure.ADC_Mode               = ADC_Mode_Independent;
    ADC_InitStructure.ADC_ScanConvMode       = ENABLE;
    ADC_InitStructure.ADC_ContinuousConvMode = ENABLE;
    ADC_InitStructure.ADC_ExternalTrigConv   = ADC_ExternalTrigConv_None;
    ADC_InitStructure.ADC_DataAlign          = ADC_DataAlign_Right;
    ADC_InitStructure.ADC_NbrOfChannel       = 4;
    ADC_Init(ADC1, &ADC_InitStructure);

    ADC_RegularChannelConfig(ADC1, ADC_Channel_3, 1, ADC_SampleTime_241Cycles); // PD2
    ADC_RegularChannelConfig(ADC1, ADC_Channel_4, 2, ADC_SampleTime_241Cycles); // PD3
    ADC_RegularChannelConfig(ADC1, ADC_Channel_1, 3, ADC_SampleTime_241Cycles); // PA1
    ADC_RegularChannelConfig(ADC1, ADC_Channel_0, 4, ADC_SampleTime_241Cycles); // PA2

    ADC_DMACmd(ADC1, ENABLE);
    ADC_Cmd(ADC1, ENABLE);

    ADC_ResetCalibration(ADC1);
    while(ADC_GetResetCalibrationStatus(ADC1));
    ADC_StartCalibration(ADC1);
    while(ADC_GetCalibrationStatus(ADC1));

    ADC_SoftwareStartConvCmd(ADC1, ENABLE);
}

/* Mede o offset em repouso do amplificador LM358 (PA2) no boot */
void LM358_CalibrarOffset(void)
{
    u32 soma_raw = 0;
    u8 i;

    Delay_Ms(100);
    for(i = 0; i < 16; i++) {
        soma_raw += adc_buffer[3]; // PA2 = Corrente LiFe
        Delay_Ms(5);
    }
    life_izero_mv = (((int32_t)(soma_raw / 16)) * VREF_MV) / ADC_MAX;
    printf("Offset LM358 (LiFe) calibrado: %ld mV\r\n", life_izero_mv);
}

/* =========================================================================
 * 4. DRIVER SPI1 E GRAVA??O DE SETORES NO CART?O SD (PC1, PC5, PC6, PC7)
 * ========================================================================= */
void SPI1_SD_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    SPI_InitTypeDef  SPI_InitStructure = {0};

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC | RCC_APB2Periph_SPI1, ENABLE);

    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_1;
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOC, &GPIO_InitStructure);
    SD_CS_HIGH();

    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_5 | GPIO_Pin_6;
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOC, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin  = GPIO_Pin_7;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOC, &GPIO_InitStructure);

    SPI_InitStructure.SPI_Direction         = SPI_Direction_2Lines_FullDuplex;
    SPI_InitStructure.SPI_Mode              = SPI_Mode_Master;
    SPI_InitStructure.SPI_DataSize          = SPI_DataSize_8b;
    SPI_InitStructure.SPI_CPOL              = SPI_CPOL_Low;
    SPI_InitStructure.SPI_CPHA              = SPI_CPHA_1Edge;
    SPI_InitStructure.SPI_NSS               = SPI_NSS_Soft;
    SPI_InitStructure.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_128; // 375 kHz inicial
    SPI_InitStructure.SPI_FirstBit          = SPI_FirstBit_MSB;
    SPI_InitStructure.SPI_CRCPolynomial     = 7;
    SPI_Init(SPI1, &SPI_InitStructure);

    SPI_Cmd(SPI1, ENABLE);
}

u8 SPI1_TransferByte(u8 data)
{
    while(SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_TXE) == RESET);
    SPI_I2S_SendData(SPI1, data);
    while(SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET);
    return SPI_I2S_ReceiveData(SPI1);
}

u8 SD_SendCmd(u8 cmd, u32 arg, u8 crc)
{
    u8 r1, retry = 0;

    SPI1_TransferByte(0xFF);
    SD_CS_LOW();
    SPI1_TransferByte(0xFF);

    SPI1_TransferByte(0x40 | cmd);
    SPI1_TransferByte((u8)(arg >> 24));
    SPI1_TransferByte((u8)(arg >> 16));
    SPI1_TransferByte((u8)(arg >> 8));
    SPI1_TransferByte((u8)arg);
    SPI1_TransferByte(crc);

    do {
        r1 = SPI1_TransferByte(0xFF);
        retry++;
    } while((r1 & 0x80) && (retry < 10));

    return r1;
}

u8 SD_Card_Init(void)
{
    u8 i, r1, ocr[4];
    u16 retry = 0;

    SD_CS_HIGH();
    for(i = 0; i < 10; i++) SPI1_TransferByte(0xFF);

    r1 = SD_SendCmd(0, 0, 0x95);
    SD_CS_HIGH();
    SPI1_TransferByte(0xFF);
    if(r1 != 0x01) return 1;

    r1 = SD_SendCmd(8, 0x000001AA, 0x87);
    if(r1 == 0x01) {
        for(i = 0; i < 4; i++) SPI1_TransferByte(0xFF);
    }
    SD_CS_HIGH();
    SPI1_TransferByte(0xFF);

    do {
        SD_SendCmd(55, 0, 0x65);
        SD_CS_HIGH();
        SPI1_TransferByte(0xFF);

        r1 = SD_SendCmd(41, 0x40000000, 0x77);
        SD_CS_HIGH();
        SPI1_TransferByte(0xFF);
        retry++;
    } while((r1 != 0x00) && (retry < 1000));

    if(r1 != 0x00) return 2;

    r1 = SD_SendCmd(58, 0, 0xFD);
    if(r1 == 0x00) {
        for(i = 0; i < 4; i++) ocr[i] = SPI1_TransferByte(0xFF);
        sd_is_sdhc = (ocr[0] & 0x40) ? 1 : 0;
    }
    SD_CS_HIGH();
    SPI1_TransferByte(0xFF);

    // Desabilita o SPI1 com seguran?a antes de alterar o divisor de clock para 6 MHz
    SPI_Cmd(SPI1, DISABLE);
    SPI1->CTLR1 = (SPI1->CTLR1 & ~SPI_BaudRatePrescaler_256) | SPI_BaudRatePrescaler_8;
    SPI_Cmd(SPI1, ENABLE);

    return 0;
}

u8 SD_WriteSector(u32 sector, const u8 *buf)
{
    u8 r1, resp;
    u16 i, retry = 0;
    u32 addr = sd_is_sdhc ? sector : (sector * 512);

    r1 = SD_SendCmd(24, addr, 0xFF);
    if(r1 != 0x00) {
        SD_CS_HIGH();
        return 1;
    }

    SPI1_TransferByte(0xFF);
    SPI1_TransferByte(0xFE);

    for(i = 0; i < 512; i++) {
        SPI1_TransferByte(buf[i]);
    }

    SPI1_TransferByte(0xFF);
    SPI1_TransferByte(0xFF);

    resp = SPI1_TransferByte(0xFF);
    if((resp & 0x1F) != 0x05) {
        SD_CS_HIGH();
        return 2;
    }

    while(SPI1_TransferByte(0xFF) == 0x00) {
        if(++retry > 50000) {
            SD_CS_HIGH();
            return 3;
        }
    }

    SD_CS_HIGH();
    SPI1_TransferByte(0xFF);
    return 0;
}

/* =========================================================================
 * 5. PARADA SEGURA DO SISTEMA
 * ========================================================================= */
void Sistema_Parar(const char *motivo)
{
    printf("\r\n[SISTEMA PARADO] Motivo: %s\r\n", motivo);

    SD_CS_HIGH();
    ADC_DMACmd(ADC1, DISABLE);
    ADC_Cmd(ADC1, DISABLE);
    DMA_Cmd(DMA1_Channel1, DISABLE);

    while(1) {
        __WFI();
    }
}

/* =========================================================================
 * 6. LOOP PRINCIPAL (OPERA??O EM 5,0 V + FLUSH VIA SERIAL 'p')
 * ========================================================================= */
int main(void)
{
    int32_t v_adc_mv, i_lipo_ma;
    TelemetriaPacote_t pkt;
    u32 amostras = 0;
    u8  idx_no_setor = 0;
    u32 setor_atual = SD_SETOR_INICIAL;
    u8  sd_status;

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();
    Delay_Init();
    USART_Printf_Init(115200);

    SysTick_Timebase_Init();
    ADC_DMA_Init();
    LM358_CalibrarOffset();
    SPI1_SD_Init();

    sd_status = SD_Card_Init();
    if(sd_status != 0) {
        printf("ERRO SD_Card_Init = %d (verifique PC1, PC5, PC6, PC7 e VCC=5V)\r\n", sd_status);
        Sistema_Parar("Cartao microSD nao detectado");
    }

    printf("Sistema 5V pronto (SDHC=%d)! Gravando no setor %lu... (envie 'p' para salvar e parar)\r\n",
           sd_is_sdhc, setor_atual);
    memset(sd_sector_buf, 0xFF, sizeof(sd_sector_buf));

    while(1)
    {
        pkt.magic        = 0xAA55;
        pkt.timestamp_ms = sys_millis;

        // 1. Tens?o LiPo (PD2)
        v_adc_mv      = ((int32_t)adc_buffer[0] * VREF_MV) / ADC_MAX;
        pkt.v_lipo_mv = (v_adc_mv * LIPO_V_NUM) / LIPO_V_DEN;

        // 2. Corrente LiPo (PD3 - ACS758LCB-100U @ 5,0 V)
        v_adc_mv = ((int32_t)adc_buffer[1] * VREF_MV) / ADC_MAX;
        if(v_adc_mv > ACS_VZERO_MV)
            i_lipo_ma = ((v_adc_mv - ACS_VZERO_MV) * 1000000LL) / ACS_SENS_UV_PER_A;
        else
            i_lipo_ma = 0;
        pkt.i_lipo_ca = (int16_t)(i_lipo_ma / 10);

        // 3. Tens?o LiFe (PA1)
        v_adc_mv      = ((int32_t)adc_buffer[2] * VREF_MV) / ADC_MAX;
        pkt.v_life_mv = (u16)((v_adc_mv * LIFE_V_NUM) / LIFE_V_DEN);

        // 4. Corrente LiFe (PA2 - Shunt + LM358 com desconto de offset)
        v_adc_mv = ((int32_t)adc_buffer[3] * VREF_MV) / ADC_MAX;
        if(v_adc_mv > life_izero_mv)
            pkt.i_life_ma = (u16)(((v_adc_mv - life_izero_mv) * 1000) / LIFE_I_FACTOR_MV_A);
        else
            pkt.i_life_ma = 0;

        amostras++;

        // Copia pacote de 16 bytes para o buffer de setor
        memcpy(&sd_sector_buf[idx_no_setor * sizeof(TelemetriaPacote_t)], &pkt, sizeof(TelemetriaPacote_t));
        idx_no_setor++;

        // Imprime resumo peri¨®dico na serial
        if((amostras % PRINT_CADA_N) == 0) {
            printf("[t=%lums | Setor:%lu] LiPo: %ld.%02ld V | %d.%02d A || LiFe: %u.%02u V | %u.%02u A\r\n",
                   pkt.timestamp_ms, setor_atual,
                   pkt.v_lipo_mv / 1000, (pkt.v_lipo_mv % 1000) / 10,
                   pkt.i_lipo_ca / 100, (pkt.i_lipo_ca < 0 ? -pkt.i_lipo_ca : pkt.i_lipo_ca) % 100,
                   pkt.v_life_mv / 1000, (pkt.v_life_mv % 1000) / 10,
                   pkt.i_life_ma / 1000, (pkt.i_life_ma % 1000) / 10);
        }

        // Grava fisicamente no SD a cada 32 pacotes (512 bytes)
        if(idx_no_setor >= 32) {
            u8 wr_err = SD_WriteSector(setor_atual, sd_sector_buf);
            if(wr_err != 0) {
                printf(" -> ERRO ao gravar setor %lu (codigo %d)\r\n", setor_atual, wr_err);
                Sistema_Parar("Falha de escrita no cartao SD");
            }
            setor_atual++;
            idx_no_setor = 0;
            memset(sd_sector_buf, 0xFF, sizeof(sd_sector_buf));
        }

        // Verifica comando serial 'p' ou 'P' para fazer flush do setor incompleto antes de desligar
        if(USART_GetFlagStatus(USART1, USART_FLAG_RXNE) != RESET) {
            u8 cmd = USART_ReceiveData(USART1);
            if(cmd == 'p' || cmd == 'P') {
                if(idx_no_setor > 0) {
                    if(SD_WriteSector(setor_atual, sd_sector_buf) == 0) {
                        printf(" -> Setor final %lu salvo (%u amostras)!\r\n", setor_atual, idx_no_setor);
                    }
                }
                Sistema_Parar("Encerrado com flush seguro pelo usuario");
            }
        }

        Delay_Ms(INTERVALO_MS);
    }
}