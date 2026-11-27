#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/adc.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "hardware/pwm.h"
#include <stdlib.h>

/* ========== PINOS (no Wokwi, usar os do diagram.json) ========== */
#define BTN_PIN        19   /* botão */
#define RGB_R  13   /* LED que mostra o status do clique */
#define RGB_G  14   /* LED que pisca conforme o ADC */
#define RGB_B  15   /* LED que pisca conforme o ADC */
#define LED_1  16   /* LED que pisca conforme o ADC */

#define ADC_PIN        26   /* joystick X (GP26 = canal 0) */
#define ADC_CHANNEL    0

/* ========== TEMPOS ========== */
#define DEBOUNCE_MS             50
#define BLINK_FASTEST_MS        0    /* ADC = 0    */
#define BLINK_SLOWEST_MS        255  /* ADC = 4095 */
#define DEADZONE         82    /* 2% de 4095 */


/* ========== RECURSOS DO RTOS ========== */
SemaphoreHandle_t xSemaphoreBtn;    /* ISR         -> button_task */
QueueHandle_t xQueueAdc, xQueueLock;       /* adc_task    -> blink_task  */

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

void pwm_pin_init(uint pin) {
    gpio_set_function(pin, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(pin);
    pwm_set_wrap(slice, 4095);
    pwm_set_gpio_level(pin, 0);
    pwm_set_enabled(slice, true);
}
void rgb_set(uint16_t r, uint16_t g, uint16_t b) {
    pwm_set_gpio_level(RGB_R, r);
    pwm_set_gpio_level(RGB_G, g);
    pwm_set_gpio_level(RGB_B, b);
}

/* ================================================================ */
/*                             TASKS                                */
/* ================================================================ */

#define AVG_N 5

/* Lê o X, faz média móvel e só envia se mudou mais de 2% */
void adc_task(void *p) {
    adc_init();
    adc_gpio_init(ADC_PIN);
    adc_select_input(ADC_CHANNEL);

    int buf[AVG_N] = {0};
    int idx = 0;
    int sum = 0;
    int last = -1000;  /* garante que o 1º valor seja enviado */

    while (true) {
        int raw = adc_read();

        sum -= buf[idx];
        buf[idx] = raw;
        sum += raw;
        idx = (idx + 1) % AVG_N;

        int avg = sum / AVG_N;

        if (abs(avg - last) > DEADZONE) {
            xQueueSend(xQueueAdc, &avg, 0);
            last = avg;
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void lock_task(void *p){
    gpio_init(BTN_PIN);
    gpio_set_dir(BTN_PIN, GPIO_IN);
    gpio_pull_up(BTN_PIN);
    gpio_set_irq_enabled_with_callback(BTN_PIN, GPIO_IRQ_EDGE_FALL, true, &btn_callback);

    gpio_init(LED_1);
    gpio_set_dir(LED_1, GPIO_OUT);
    gpio_put(LED_1, 0);

    int i;
    while (true) {
        if (xSemaphoreTake(xSemaphoreBtn, portMAX_DELAY)==pdTRUE){
            wait_button_release();
            i = 1;
            gpio_put(LED_1, 1);
            xQueueSend(xQueueLock, &i, 0);
            if (xSemaphoreTake(xSemaphoreBtn, pdMS_TO_TICKS(3000))== pdTRUE){
                wait_button_release();
                i = 0;
                xQueueSend(xQueueLock, &i, 0);
                gpio_put(LED_1, 0);
            } else{
                bool led = 1;
                for (int c = 0; c<16;c++){
                    if (xSemaphoreTake(xSemaphoreBtn, pdMS_TO_TICKS(125))== pdTRUE){
                        wait_button_release();
                        
                        i = 0;
                        xQueueSend(xQueueLock, &i, 0);
                        gpio_put(LED_1, 0);
                        break;
                 }     else{
                    led = !led;
                    gpio_put(LED_1, led);
                 }  
                }
                i = 0;
                xQueueSend(xQueueLock, &i, 0);  
                gpio_put(LED_1, 0);
            }
        }
    }
}

void pwm_task(void *p){
    pwm_pin_init(RGB_R);
    pwm_pin_init(RGB_G);
    pwm_pin_init(RGB_B);

    int locked = 0, adc = 0, last = 0;
    while (true) {
        xQueueReceive(xQueueLock, &locked, 0);                 /* atualiza se mudou */
        if (xQueueReceive(xQueueAdc, &adc, pdMS_TO_TICKS(100)) == pdTRUE && !locked) {
            last = adc;                                         /* só guarda destravado */
        }
        if (locked) rgb_set(0, last, 0);
        else        rgb_set(last, 0, 0);
    }
}




/* ================================================================ */
/*                              MAIN                                */
/* ================================================================ */
int main(void) {
    stdio_init_all();

    xSemaphoreBtn = xSemaphoreCreateBinary();

    xQueueAdc = xQueueCreate(8, sizeof(int));
    xQueueLock = xQueueCreate(8, sizeof(int));


    xTaskCreate(pwm_task, "PWM", 1024, NULL, 1, NULL);
    xTaskCreate(adc_task, "ADC", 1024, NULL, 1, NULL);
    xTaskCreate(lock_task, "LOCK", 1024, NULL, 1, NULL);


    vTaskStartScheduler();

    while (true) {
    }
}