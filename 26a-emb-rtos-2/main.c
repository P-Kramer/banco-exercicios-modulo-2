#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/adc.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

/* ========== PINOS (no Wokwi, usar os do diagram.json) ========== */
#define BTN_PIN        20   /* botão */
#define LED_1_PIN  17   /* LED que mostra o status do clique */
#define LED_2_PIN  16   /* LED que pisca conforme o ADC */


/* ========== TEMPOS ========== */
#define DEBOUNCE_MS             50

/* ========== DEBUG (comentar antes dos testes) ========== */
#define DEBUG 1

/* ========== RECURSOS DO RTOS ========== */
SemaphoreHandle_t xSemaphoreBtn;    /* ISR         -> button_task */
SemaphoreHandle_t xSemaphoreLed1, xSemaphoreLed2;  /* button_task -> adc_task    */
QueueHandle_t xQueueId;           /* adc_task -> uart_task */      /* adc_task    -> blink_task  */

/* ================================================================ */
/*                              ISR                                 */
/* ================================================================ */

/* Só avisa a button_task que o botão foi apertado */
void btn_callback(uint gpio, uint32_t events) {
    if (events == GPIO_IRQ_EDGE_FALL) {

        xSemaphoreGiveFromISR(xSemaphoreBtn, 0);
    }
}

/* ================================================================ */
/*                            FUNÇÕES                               */
/* ================================================================ */

/* Espera o dedo sair do botão e ignora o "tremido" do contato */
void wait_button_release(void) {
    while (gpio_get(BTN_PIN) == 0) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    vTaskDelay(pdMS_TO_TICKS(DEBOUNCE_MS));
    xSemaphoreTake(xSemaphoreBtn, 0);  /* descarta cliques falsos */
}



/* ================================================================ */
/*                             TASKS                                */
/* ================================================================ */

void uart_task(void* p) {
    while (1) {
        if (uart_is_readable(uart0)) {
            char r = uart_getc(uart0);
            int id = r - 48;
            if ((id == 1) || (id == 2)) {
                printf("%d \n", id);
                xQueueSend(xQueueId, &id, 0);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* Detecta o duplo clique e avisa a adc_task */
void decision_task(void *p) {
    gpio_init(BTN_PIN);
    gpio_set_dir(BTN_PIN, GPIO_IN);
    gpio_pull_up(BTN_PIN);
    gpio_set_irq_enabled_with_callback(BTN_PIN, GPIO_IRQ_EDGE_FALL, true, &btn_callback);
    int id;


    while (true) {
        if (xQueueReceive(xQueueId, &id, portMAX_DELAY) == pdTRUE){
            xSemaphoreTake(xSemaphoreBtn, pdMS_TO_TICKS(0));
            if (xSemaphoreTake(xSemaphoreBtn, pdMS_TO_TICKS(2000)) == pdTRUE){
                if (id == 1){
                    xSemaphoreGive(xSemaphoreLed1);
                    wait_button_release();
                    }
            else if (id == 2){
                    xSemaphoreGive(xSemaphoreLed2);
                    wait_button_release();
            }

        }
    }
}
}



/* Pisca o LED BLINK_TIMES vezes na velocidade do ADC */
void led1_task(void *p) {
    gpio_init(LED_1_PIN);
    gpio_set_dir(LED_1_PIN, GPIO_OUT);
    gpio_put(LED_1_PIN, 0);  /* começa apagado */
    bool led1 = false;



    while (true) {
        /* Espera um valor de ADC (vem só depois de um duplo clique) */
        if (xSemaphoreTake(xSemaphoreLed1, portMAX_DELAY) == pdTRUE) {
            led1 = !led1;
            gpio_put(LED_1_PIN, led1);
        }
    }
}

/* Pisca o LED BLINK_TIMES vezes na velocidade do ADC */
void led2_task(void *p) {
    gpio_init(LED_2_PIN);
    gpio_set_dir(LED_2_PIN, GPIO_OUT);
    gpio_put(LED_2_PIN, 0);  /* começa apagado */
    bool led2 = false;



    while (true) {
        /* Espera um valor de ADC (vem só depois de um duplo clique) */
        if (xSemaphoreTake(xSemaphoreLed2, portMAX_DELAY) == pdTRUE) {
            led2 = !led2;
            gpio_put(LED_2_PIN, led2);
        }
    }
}

/* ================================================================ */
/*                              MAIN                                */
/* ================================================================ */
int main(void) {
    stdio_init_all();

    xSemaphoreBtn = xSemaphoreCreateBinary();
    xSemaphoreLed1 = xSemaphoreCreateBinary();
    xSemaphoreLed2 = xSemaphoreCreateBinary();
    xQueueId = xQueueCreate(8, sizeof(int));

    xTaskCreate(decision_task, "Decision", 1024, NULL, 1, NULL);
    xTaskCreate(uart_task, "UART", 1024, NULL, 1, NULL);
    xTaskCreate(led1_task, "Led 1", 1024, NULL, 1, NULL);
    xTaskCreate(led2_task, "Led 2", 1024, NULL, 1, NULL);


    vTaskStartScheduler();

    while (true) {
    }
}