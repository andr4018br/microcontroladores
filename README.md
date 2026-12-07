# Telemetria de Baterias (LiPo & LiFe) — CH32V003F4P6

[![MCU](https://img.shields.io/badge/MCU-WCH%20CH32V003F4P6-blue.svg)]()
[![Core](https://img.shields.io/badge/Core-RISC--V%20QingKe%20V2A%20%40%2048MHz-green.svg)]()
[![IDE](https://img.shields.io/badge/IDE-MounRiver%20Studio-orange.svg)]()

Firmware embarcado em C para o microcontrolador **CH32V003F4P6** (16 KB Flash / 2 KB RAM), desenvolvido para monitoramento de tensão e corrente de baterias **LiPo** e **LiFe** em sistemas de telemetria de aeromodelos (AeroDesign), utilizando **ADC + DMA**, **SPI** e **UART**.

---

## Sumário
- [Visão Geral](#visão-geral)
- [Pinout e Mapeamento de Hardware](#pinout-e-mapeamento-de-hardware)
- [Equações de Calibração](#equações-de-calibração)
- [Estrutura do Repositório](#estrutura-do-repositório)
- [Como Compilar e Gravar](#como-compilar-e-gravar)
- [Notas de Hardware](#notas-de-hardware)

---

## Visão Geral

* **Aquisição Analógica via DMA (`ADC1` + `DMA1_Channel1`):** Varredura contínua de 4 canais em modo circular (`DMA_Mode_Circular`), atualizando um buffer na RAM sem bloquear a CPU.
* **Aritmética em Ponto Fixo (Inteiros 32-bit):** Conversão direta para milivolts (`mV`) e miliamperes (`mA`) sem bibliotecas de ponto flutuante (`float`), preservando memória Flash e RAM.
* **Barramento SPI1 Master:** Configurado nos pinos `PC1`, `PC5`, `PC6` e `PC7` para gravação de logs de voo em cartão microSD.
* **Telemetria / Depuração Serial:** Saída formatada via `USART1` (`115200 bps`, `8N1`).

---

## Pinout e Mapeamento de Hardware

### 1. Entradas Analógicas (`ADC1` — 10 bits, `Vref = 3,3 V`)

| Sinal no Esquemático | Pino Físico (TSSOP-20) | Pino | Canal ADC1 | Buffer DMA | Condicionamento / Sensor |
| :--- | :---: | :---: | :---: | :---: | :--- |
| `TENSAO_LIPO_ADC` | 19 | **PD2** | `ADC_Channel_3` | `adc_buffer[0]` | Divisor resistivo `20 kΩ / 3,3 kΩ` |
| `CORRENTE_LIPO_ADC` | 20 | **PD3** | `ADC_Channel_4` | `adc_buffer[1]` | Sensor Hall **ACS758LCB-100U** (0–100 A) |
| `TENSAO_LIFE_ADC` | 5 | **PA1** | `ADC_Channel_1` | `adc_buffer[2]` | Divisor resistivo `330 Ω / 270 Ω` |
| `CORRENTE_LIFE_ADC` | 6 | **PA2** | `ADC_Channel_0` | `adc_buffer[3]` | Shunt `100 mΩ` + LM358 (`G = 15,24×`) |

### 2. Barramento SPI1 (Armazenamento / microSD)

| Função | Pino Físico | Pino | Modo GPIO |
| :--- | :---: | :---: | :--- |
| `CS / NSS` | 11 | **PC1** | `GPIO_Mode_Out_PP` (Chip Select via software) |
| `SCK` | 15 | **PC5** | `GPIO_Mode_AF_PP` (`SPI1_SCK`) |
| `MOSI` | 16 | **PC6** | `GPIO_Mode_AF_PP` (`SPI1_MOSI`) |
| `MISO` | 17 | **PC7** | `GPIO_Mode_IPU` (`SPI1_MISO`) |

### 3. Gravação e Serial (`WCH-LinkE`)

| Função | Pino | Conexão no Gravador |
| :--- | :---: | :--- |
| Alimentação | `VDD` / `VSS` | `3V3` e `GND` |
| Programação / Debug | **PD1** | `SWDIO` (`SWIO`) |
| Serial TX (`printf`) | **PD5** | `RX` (`115200 baud`) |

---

## Equações de Calibração

Todas as conversões são executadas em números inteiros (`int32_t`):

* **Tensão no ADC:**
  $$V_{\text{adc}} = \frac{\text{raw} \times 3300}{1023}\text{ [mV]}$$
* **Tensão LiPo (`PD2`):**
  $$V_{\text{LiPo}} = V_{\text{adc}} \times \frac{233}{33}$$
* **Corrente LiPo (`PD3` — ACS758LCB-100U @ 3,3 V):**
  $$I_{\text{LiPo}} = \frac{(V_{\text{adc}} - 396) \times 10^6}{26400}\text{ [mA]}$$
* **Tensão LiFe (`PA1`):**
  $$V_{\text{LiFe}} = V_{\text{adc}} \times \frac{600}{270}$$
* **Corrente LiFe (`PA2`):**
  $$I_{\text{LiFe}} = \frac{V_{\text{adc}} \times 1000}{1524}\text{ [mA]}$$

---

## Estrutura do Repositório

```text
CH32V003F4P/
├── Core/                 # Núcleo RISC-V (QingKe V2A)
├── Debug/                # Rotinas de Delay e USART_Printf
├── Ld/                   # Linker script (16 KB Flash / 2 KB RAM)
├── Peripheral/           # Drivers periféricos WCH (ADC, DMA, GPIO, RCC, SPI)
├── Startup/              # Inicialização em Assembly
├── User/
│   ├── main.c            # Código principal (ADC+DMA, cálculos e SPI)
│   ├── ch32v00x_conf.h   # Habilitação dos headers dos periféricos
│   ├── ch32v00x_it.c     # Vetores de interrupção
│   └── system_ch32v00x.c # Configuração de clock (HSI 48 MHz)
├── .gitignore            # Ignora arquivos compilados (obj/, Debug/)
└── README.md
