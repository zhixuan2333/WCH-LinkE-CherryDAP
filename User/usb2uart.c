#include "usb2uart.h"
#include "irq.h"

/*
 * USB CDC <-> USART3 bridge (TX = PB10, RX = PB11).
 *
 * RX: DMA1_Channel3 runs in circular mode into uart_rx_dma_buf. New bytes are
 *     moved into g_uartrx from the DMA half/complete interrupts and the USART
 *     IDLE interrupt, so the DMA never has to be stopped and nothing is lost.
 * TX: chry_dap_usb2uart_uart_send_bydma() starts DMA1_Channel2; its transfer
 *     complete interrupt reports back via chry_dap_usb2uart_uart_send_complete().
 */

#define UART_RX_DMA DMA1_Channel3
#define UART_TX_DMA DMA1_Channel2

static uint8_t uart_rx_dma_buf[UART_DMA_BUF_LEN];
static uint16_t uart_rx_pos;
static volatile uint16_t uart_tx_len;

void USART3_IRQHandler(void) IRQ_HANDLER;
void DMA1_Channel2_IRQHandler(void) IRQ_HANDLER;
void DMA1_Channel3_IRQHandler(void) IRQ_HANDLER;

static void uart_rx_flush(void)
{
    uint16_t pos = UART_DMA_BUF_LEN - UART_RX_DMA->CNTR;

    if (pos == UART_DMA_BUF_LEN) {
        pos = 0;
    }
    if (pos == uart_rx_pos) {
        return;
    }
    if (pos > uart_rx_pos) {
        chry_ringbuffer_write(&g_uartrx, &uart_rx_dma_buf[uart_rx_pos], pos - uart_rx_pos);
    } else {
        chry_ringbuffer_write(&g_uartrx, &uart_rx_dma_buf[uart_rx_pos], UART_DMA_BUF_LEN - uart_rx_pos);
        chry_ringbuffer_write(&g_uartrx, &uart_rx_dma_buf[0], pos);
    }
    uart_rx_pos = pos;
}

static void uart_dma_init(void)
{
    DMA_InitTypeDef DMA_InitStructure = { 0 };

    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);

    DMA_DeInit(UART_TX_DMA);
    DMA_InitStructure.DMA_PeripheralBaseAddr = (uint32_t)(&USART3->DATAR);
    DMA_InitStructure.DMA_MemoryBaseAddr = 0;
    DMA_InitStructure.DMA_DIR = DMA_DIR_PeripheralDST;
    DMA_InitStructure.DMA_BufferSize = 0;
    DMA_InitStructure.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
    DMA_InitStructure.DMA_MemoryInc = DMA_MemoryInc_Enable;
    DMA_InitStructure.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
    DMA_InitStructure.DMA_MemoryDataSize = DMA_MemoryDataSize_Byte;
    DMA_InitStructure.DMA_Mode = DMA_Mode_Normal;
    DMA_InitStructure.DMA_Priority = DMA_Priority_High;
    DMA_InitStructure.DMA_M2M = DMA_M2M_Disable;
    DMA_Init(UART_TX_DMA, &DMA_InitStructure);
    DMA_ITConfig(UART_TX_DMA, DMA_IT_TC, ENABLE);

    DMA_DeInit(UART_RX_DMA);
    DMA_InitStructure.DMA_MemoryBaseAddr = (uint32_t)uart_rx_dma_buf;
    DMA_InitStructure.DMA_DIR = DMA_DIR_PeripheralSRC;
    DMA_InitStructure.DMA_BufferSize = UART_DMA_BUF_LEN;
    DMA_InitStructure.DMA_Mode = DMA_Mode_Circular;
    DMA_InitStructure.DMA_Priority = DMA_Priority_VeryHigh;
    DMA_Init(UART_RX_DMA, &DMA_InitStructure);
    DMA_ITConfig(UART_RX_DMA, DMA_IT_HT | DMA_IT_TC, ENABLE);
    uart_rx_pos = 0;
    DMA_Cmd(UART_RX_DMA, ENABLE);

    NVIC_EnableIRQ(DMA1_Channel2_IRQn);
    NVIC_EnableIRQ(DMA1_Channel3_IRQn);
}

static void uart_config(uint32_t baudrate, uint8_t stopbits, uint8_t parity)
{
    USART_InitTypeDef USART_InitStructure = { 0 };

    USART_InitStructure.USART_BaudRate = baudrate;
    USART_InitStructure.USART_WordLength = USART_WordLength_8b;

    /* Number of stop bits (0: 1 stop bit; 1: 1.5 stop bits; 2: 2 stop bits). */
    if (stopbits == 1) {
        USART_InitStructure.USART_StopBits = USART_StopBits_1_5;
    } else if (stopbits == 2) {
        USART_InitStructure.USART_StopBits = USART_StopBits_2;
    } else {
        USART_InitStructure.USART_StopBits = USART_StopBits_1;
    }

    /* Check digit (0: None; 1: Odd; 2: Even; 3: Mark; 4: Space); */
    if (parity == 1) {
        USART_InitStructure.USART_Parity = USART_Parity_Odd;
        USART_InitStructure.USART_WordLength = USART_WordLength_9b;
    } else if (parity == 2) {
        USART_InitStructure.USART_Parity = USART_Parity_Even;
        USART_InitStructure.USART_WordLength = USART_WordLength_9b;
    } else {
        USART_InitStructure.USART_Parity = USART_Parity_No;
    }
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART3, &USART_InitStructure);
}

void uartx_preinit(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = { 0 };

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);

    /* Drive TX high before handing it to the USART, otherwise the line glitches low */
    GPIO_SetBits(GPIOB, GPIO_Pin_10);
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    USART3->CTLR1 &= ~(USART_CTLR1_TE | USART_CTLR1_RE);

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_11;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    uart_dma_init();
    USART_DMACmd(USART3, USART_DMAReq_Rx | USART_DMAReq_Tx, ENABLE);
    uart_config(115200, 0, 0);
    USART_ITConfig(USART3, USART_IT_IDLE, ENABLE);
    NVIC_EnableIRQ(USART3_IRQn);
    USART_Cmd(USART3, ENABLE);
}

void chry_dap_usb2uart_uart_config_callback(struct cdc_line_coding *line_coding)
{
    USART_Cmd(USART3, DISABLE);
    uart_config(line_coding->dwDTERate, line_coding->bCharFormat, line_coding->bParityType);
    USART_Cmd(USART3, ENABLE);
}

void chry_dap_usb2uart_uart_send_bydma(uint8_t *data, uint16_t len)
{
    DMA_Cmd(UART_TX_DMA, DISABLE);
    UART_TX_DMA->MADDR = (uint32_t)data;
    UART_TX_DMA->CNTR = len;
    uart_tx_len = len;
    DMA_Cmd(UART_TX_DMA, ENABLE);
}

void USART3_IRQHandler(void)
{
    if (USART_GetITStatus(USART3, USART_IT_IDLE) != RESET) {
        /* IDLE is cleared by reading STATR then DATAR */
        (void)USART3->STATR;
        (void)USART3->DATAR;
        uart_rx_flush();
    }
}

void DMA1_Channel3_IRQHandler(void)
{
    if (DMA_GetITStatus(DMA1_IT_HT3) != RESET || DMA_GetITStatus(DMA1_IT_TC3) != RESET) {
        DMA_ClearITPendingBit(DMA1_IT_HT3 | DMA1_IT_TC3);
        uart_rx_flush();
    }
}

void DMA1_Channel2_IRQHandler(void)
{
    if (DMA_GetITStatus(DMA1_IT_TC2) != RESET) {
        DMA_ClearITPendingBit(DMA1_IT_TC2);
        DMA_Cmd(UART_TX_DMA, DISABLE);
        chry_dap_usb2uart_uart_send_complete(uart_tx_len);
    }
}
