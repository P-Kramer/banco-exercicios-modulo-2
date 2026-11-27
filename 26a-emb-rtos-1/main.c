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
#define LED_CLICK_PIN  17   /* LED que mostra o status do clique */
#define LED_BLINK_PIN  16   /* LED que pisca conforme o ADC */
#define ADC_PIN        26   /* joystick X (GP26 = canal 0) */
#define ADC_CHANNEL    0

/* ========== TEMPOS ========== */
#define DOUBLE_CLICK_WINDOW_MS  1000  /* tempo máximo entre os 2 cliques */
#define DEBOUNCE_MS             50
#define CLICK_LED_BLINK_MS      150
#define CLICK_LED_BLINKS        3     /* piscadas do LED click no duplo clique */
#define BLINK_TIMES             10    /* piscadas do LED piscante */
#define BLINK_FASTEST_MS        50    /* ADC = 0    */
#define BLINK_SLOWEST_MS        1000  /* ADC = 4095 */

/* ========== DEBUG (comentar antes dos testes) ========== */
#define DEBUG 1

/* ========== RECURSOS DO RTOS ========== */
SemaphoreHandle_t xSemaphoreBtn;    /* ISR         -> button_task */
SemaphoreHandle_t xSemaphoreClick;  /* button_task -> adc_task    */
QueueHandle_t xQueueAdcValue;       /* adc_task    -> blink_task  */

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

/* Converte o ADC (0 a 4095) em tempo de pisca (50 a 1000 ms) */
int adc_to_blink_ms(int adc_value) {
    return BLINK_FASTEST_MS + adc_value * (BLINK_SLOWEST_MS - BLINK_FASTEST_MS) / 4095;
}

/* ================================================================ */
/*                             TASKS                                */
/* ================================================================ */

/* Detecta o duplo clique e avisa a adc_task */
void button_task(void *p) {
    gpio_init(BTN_PIN);
    gpio_set_dir(BTN_PIN, GPIO_IN);
    gpio_pull_up(BTN_PIN);
    gpio_set_irq_enabled_with_callback(BTN_PIN, GPIO_IRQ_EDGE_FALL, true, &btn_callback);

    gpio_init(LED_CLICK_PIN);
    gpio_set_dir(LED_CLICK_PIN, GPIO_OUT);
    gpio_put(LED_CLICK_PIN, 0);

    while (true) {
        /* 1) Espera o primeiro clique */
        if (xSemaphoreTake(xSemaphoreBtn, portMAX_DELAY) == pdTRUE) {
            TickType_t first_click_time = xTaskGetTickCount();
            gpio_put(LED_CLICK_PIN, 1);
#if DEBUG
            printf("[BTN] 1o clique\n");
#endif
            wait_button_release();

            /* 2) Calcula quanto tempo ainda sobra da janela de 1 s */
            TickType_t time_passed = xTaskGetTickCount() - first_click_time;
            TickType_t window = pdMS_TO_TICKS(DOUBLE_CLICK_WINDOW_MS);
            TickType_t time_left = 0;
            if (time_passed < window) {
                time_left = window - time_passed;
            }

            /* 3) Espera o segundo clique só pelo tempo que sobrou */
            if (time_left > 0 && xSemaphoreTake(xSemaphoreBtn, time_left) == pdTRUE) {
                /* Duplo clique válido */
#if DEBUG
                printf("[BTN] DUPLO CLIQUE\n");
#endif
                xSemaphoreGive(xSemaphoreClick);

                /* Pisca o LED click para confirmar */
                for (int i = 0; i < CLICK_LED_BLINKS; i++) {
                    gpio_put(LED_CLICK_PIN, 0);
                    vTaskDelay(pdMS_TO_TICKS(CLICK_LED_BLINK_MS));
                    gpio_put(LED_CLICK_PIN, 1);
                    vTaskDelay(pdMS_TO_TICKS(CLICK_LED_BLINK_MS));
                }

                wait_button_release();
            } else {
#if DEBUG
                printf("[BTN] timeout: descartado\n");
#endif
            }

            /* 4) Confirmado ou estourou o tempo: apaga o LED click */
            gpio_put(LED_CLICK_PIN, 0);
        }
    }
}

/* Lê o ADC sempre que chega um duplo clique */
void adc_task(void *p) {
    adc_init();
    adc_gpio_init(ADC_PIN);

    while (true) {
        if (xSemaphoreTake(xSemaphoreClick, portMAX_DELAY) == pdTRUE) {
            adc_select_input(ADC_CHANNEL);
            int adc_value = adc_read();
#if DEBUG
            printf("[ADC] X lido no clique = %d\n", adc_value);
#endif
            xQueueSend(xQueueAdcValue, &adc_value, 0);
        }
    }
}

/* Pisca o LED BLINK_TIMES vezes na velocidade do ADC */
void blink_task(void *p) {
    gpio_init(LED_BLINK_PIN);
    gpio_set_dir(LED_BLINK_PIN, GPIO_OUT);
    gpio_put(LED_BLINK_PIN, 0);  /* começa apagado */

    int adc_value;

    while (true) {
        /* Espera um valor de ADC (vem só depois de um duplo clique) */
        if (xQueueReceive(xQueueAdcValue, &adc_value, portMAX_DELAY) == pdTRUE) {
            int blink_ms = adc_to_blink_ms(adc_value);
            int count = 0;
#if DEBUG
            printf("[BLINK] ADC = %d -> %d ms aceso + %d ms apagado (%d vezes)\n",
                   adc_value, blink_ms, blink_ms, BLINK_TIMES);
#endif

            while (count < BLINK_TIMES) {
                gpio_put(LED_BLINK_PIN, 1);
                vTaskDelay(pdMS_TO_TICKS(blink_ms));
                gpio_put(LED_BLINK_PIN, 0);

                /* Espera a metade apagada. Se chegar valor novo, recomeça na nova velocidade */
                if (xQueueReceive(xQueueAdcValue, &adc_value, pdMS_TO_TICKS(blink_ms)) == pdTRUE) {
                    blink_ms = adc_to_blink_ms(adc_value);
                    count = 0;
#if DEBUG
                    printf("[BLINK] novo valor: ADC = %d -> %d ms\n", adc_value, blink_ms);
#endif
                } else {
                    count++;
                }
            }
#if DEBUG
            printf("[BLINK] fim\n");
#endif
        }
    }
}

#if DEBUG
/* Só para debug: mostra o X ao vivo, sem precisar clicar */
void debug_task(void *p) {
    vTaskDelay(pdMS_TO_TICKS(500)); /* deixa a adc_task inicializar o ADC */
    while (true) {
        adc_select_input(ADC_CHANNEL);
        int x = adc_read();
        printf("[DEBUG] X ao vivo = %4d -> pisca a cada %4d ms\n", x, adc_to_blink_ms(x));
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
#endif

/* ================================================================ */
/*                              MAIN                                */
/* ================================================================ */
int main(void) {
    stdio_init_all();

    xSemaphoreBtn = xSemaphoreCreateBinary();
    xSemaphoreClick = xSemaphoreCreateBinary();
    xQueueAdcValue = xQueueCreate(8, sizeof(int));

    xTaskCreate(button_task, "Button", 1024, NULL, 1, NULL);
    xTaskCreate(adc_task, "ADC", 1024, NULL, 1, NULL);
    xTaskCreate(blink_task, "Blink", 1024, NULL, 1, NULL);
#if DEBUG
    xTaskCreate(debug_task, "Debug", 1024, NULL, 1, NULL);
#endif

    vTaskStartScheduler();

    while (true) {
    }
}