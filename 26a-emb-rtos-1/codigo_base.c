#include <stdio.h>

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/adc.h"
#include "hardware/pwm.h"


// ======================================================
// PINOS
// ======================================================

// LED RGB (catodo comum)
const int RGB_R = 15;
const int RGB_G = 14;
const int RGB_B = 13;

// 3 LEDs simples
const int LED_R = 19;
const int LED_G = 20;
const int LED_B = 21;

// botões (pull-up: solto = 1, apertado = 0)
const int BTN_R = 16;      // botão vermelho
const int BTN_G = 17;      // botão verde
const int BTN_B = 18;      // botão azul

const int JOY_X = 26;      // ADC0
const int JOY_Y = 27;      // ADC1


// ======================================================
// TASK
// É uma "mini main" com o próprio while(true). Todas
// começam juntas quando o vTaskStartScheduler() roda,
// e o scheduler fica alternando entre elas.
// ======================================================

// ------------------------------------------------------
// 1) ESCREVER A TASK - função com esse formato exato:
//    - void nome(void *p)
//    - tem while(true) e NUNCA retorna
// ------------------------------------------------------

void pisca_task(void *p) {

    int aceso = 0;            // variável LOCAL (não global!)

    while (true) {

        aceso = !aceso;
        gpio_put(RGB_G, aceso);

        // ------------------------------------------------
        // 2) PAUSAR A TASK - vTaskDelay (tempo em ms)
        //    - dorme e deixa as outras tasks rodarem
        //    - NÃO use sleep_ms em task (regra 4.3)
        //    - exceção: pausa de microssegundos -> sleep_us
        // ------------------------------------------------
        vTaskDelay(pdMS_TO_TICKS(500));   // 500 ms
    }
}

// ------------------------------------------------------
// 3) CRIAR A TASK - na main, ANTES do vTaskStartScheduler
//    (está lá embaixo, na parte TASKS):
//
//    xTaskCreate(pisca_task, "Pisca", 4096, NULL, 1, NULL);
//                 |           |        |     |    |  |
//                 |           |        |     |    |  handle (NULL = não precisa)
//                 |           |        |     |    prioridade (1 = normal)
//                 |           |        |     parâmetro pra task (NULL = nenhum)
//                 |           |        memória da task (4096 = padrão da disciplina)
//                 |           nome (só pra debug)
//                 função da task
//
// 4) LIGAR O RTOS - vTaskStartScheduler(), última coisa
//    da main. Daí pra frente só as tasks rodam.
// ------------------------------------------------------

// ------------------------------------------------------
// REGRAS DA PROVA
//  - task nunca retorna (sempre while(true))
//  - pausa com vTaskDelay, não sleep_ms  (regra 4.3)
//  - variáveis da task são LOCAIS        (regra 4.4)
//  - se a task deve esperar algo, a 1ª linha do while
//    é o take/receive (ela dorme até chegar o aviso)
// ------------------------------------------------------


// ======================================================
// SEMÁFORO
// É um AVISO (não carrega dado): uma parte dá o aviso
// (give) e a task que estava esperando (take) acorda.
// ======================================================

// ------------------------------------------------------
// 1) DECLARAR - global, fora da main
// ------------------------------------------------------

SemaphoreHandle_t xSemaphoreBtn;

// ------------------------------------------------------
// 2) CRIAR - na main, ANTES da IRQ e das tasks
//    (está lá embaixo: xSemaphoreCreateBinary)
// ------------------------------------------------------

// ------------------------------------------------------
// 3) DAR O AVISO (give)
//    - dentro de callback: xSemaphoreGiveFromISR(xSemaphoreBtn, 0);
//    - dentro de task:     xSemaphoreGive(xSemaphoreBtn);
// ------------------------------------------------------

// ------------------------------------------------------
// DEBOUNCE (com o relógio do RTOS - permitido)
// get_absolute_time() é PROIBIDO nos exercícios -> usa
// xTaskGetTickCountFromISR() (tick do FreeRTOS, 1 tick = 1 ms)
//
// 1) tempo: TODA borda reinicia a contagem; o clique só
//    vale se o botão ficou PARADO por DEBOUNCE_MS antes
// 2) estado: a borda tem que bater com o pino AGORA
//    (gpio_get). Pull-up: apertado = 0, solto = 1
//
// "static" dentro do callback: guarda o valor entre as
// chamadas sem ser global (regra 4.4)
// ------------------------------------------------------

#define DEBOUNCE_MS 100

void btn_callback(uint gpio, uint32_t events) {

    static TickType_t ultimo_b = 0;

    TickType_t agora = xTaskGetTickCountFromISR();


    // ---------------------------
    // B (azul)
    // ---------------------------

    if (gpio == BTN_B) {

        int estavel = (agora - ultimo_b) >= pdMS_TO_TICKS(DEBOUNCE_MS);   // estava parado?
        ultimo_b = agora;                                                  // toda borda reinicia

        // apertou = borda de descida E estava parado E pino em 0 agora
        if ((events & GPIO_IRQ_EDGE_FALL) && estavel && !gpio_get(gpio)) {
            xSemaphoreGiveFromISR(xSemaphoreBtn, 0);
        }
    }
}

// ------------------------------------------------------
// 4) ESPERAR O AVISO (take) - sempre dentro de task
//    2º argumento = quanto tempo esperar:
//    - portMAX_DELAY        -> espera PRA SEMPRE
//    - pdMS_TO_TICKS(tempo) -> espera no máximo "tempo"
//                              em MILISSEGUNDOS (ms)
//                              ex: pdMS_TO_TICKS(3000) = 3 s
//    Se o tempo acabar sem aviso -> cai no else (TIMEOUT)
// ------------------------------------------------------

void btn_task(void *p) {

    while (true) {

        if (xSemaphoreTake(xSemaphoreBtn, pdMS_TO_TICKS(3000))) {
            // aviso chegou dentro de 3000 ms -> faz algo
        } else {
            // 3000 ms sem aviso -> TIMEOUT
        }
    }
}

// ------------------------------------------------------
// REGRAS DA PROVA
//  - callback -> SEMPRE ...FromISR    (regra 4.1)
//  - task     -> NUNCA  ...FromISR    (regra 4.2)
//  - nada de flag volatile global     (regra 4.4)
// ------------------------------------------------------


// ======================================================
// FILA (QUEUE)
// É um "tubo" que leva DADOS de um lugar pro outro.
// Diferente do semáforo: além de avisar, leva um valor.
// Quem manda: send | quem recebe: receive (espera chegar).
//
// Exemplo aqui: envia_task manda um número por segundo,
// recebe_task recebe e acende o LED vermelho se for ímpar.
// ======================================================

// ------------------------------------------------------
// 1) DECLARAR - global, fora da main
// ------------------------------------------------------

QueueHandle_t xQueueNum;

// ------------------------------------------------------
// 2) CRIAR - na main, ANTES da IRQ e das tasks
//    (está lá embaixo):
//
//    xQueueNum = xQueueCreate(10, sizeof(int));
//                             |   |
//                             |   tamanho de CADA item (o tipo que vai na fila)
//                             quantos itens cabem esperando
// ------------------------------------------------------

// ------------------------------------------------------
// 3) MANDAR (send) - passa o ENDEREÇO do dado (&)
//    - dentro de task:     xQueueSend(xQueueNum, &n, 0);
//    - dentro de callback: xQueueSendFromISR(xQueueNum, &n, 0);
//    3º argumento (só na task) = quanto esperar se a fila
//    estiver CHEIA: 0 = não espera (descarta)
// ------------------------------------------------------

void envia_task(void *p) {

    int n = 0;

    while (true) {
        n++;
        xQueueSend(xQueueNum, &n, 0);
        vTaskDelay(pdMS_TO_TICKS(1000));   // 1 por segundo
    }
}

// ------------------------------------------------------
// 4) RECEBER (receive) - sempre dentro de task
//    - o dado que chegou é copiado pra variável (&n)
//    - 3º argumento = quanto esperar o dado chegar:
//      portMAX_DELAY        -> espera PRA SEMPRE
//      pdMS_TO_TICKS(tempo) -> espera no máximo "tempo" em ms
//    - se o tempo acabar sem dado -> cai no else (TIMEOUT)
// ------------------------------------------------------

void recebe_task(void *p) {

    int n;

    while (true) {

        if (xQueueReceive(xQueueNum, &n, pdMS_TO_TICKS(2000))) {
            gpio_put(RGB_R, n % 2);    // chegou: ímpar acende, par apaga
        } else {
            // 2000 ms sem dado -> TIMEOUT
        }
    }
}

// ------------------------------------------------------
// FILA x SEMÁFORO
//  - só precisa AVISAR        -> semáforo
//  - precisa MANDAR UM VALOR  -> fila
//
// REGRAS DA PROVA
//  - callback -> SEMPRE ...FromISR    (regra 4.1)
//  - task     -> NUNCA  ...FromISR    (regra 4.2)
//  - dado entre tasks vai pela fila, nunca por
//    variável global                  (regra 4.4)
// ------------------------------------------------------


// ======================================================
// JOYSTICK (ADC)
// Dois potenciômetros (X e Y). Cada um devolve uma tensão
// de 0 a 3,3 V conforme a posição -> o ADC vira número:
//    0 V -> 0  |  solto (~1,65 V) -> ~2048  |  3,3 V -> 4095
//
// Pinos com ADC e seus canais (canal = pino - 26):
//    GP26 -> canal 0 (X)  |  GP27 -> canal 1 (Y)  |  GP28 -> canal 2
//
// Inicializar (na main, já está lá embaixo):
//    adc_init();            liga o ADC
//    adc_gpio_init(pino);   prepara o pino pra leitura analógica
// ======================================================

// ------------------------------------------------------
// 1) CONVERTER + ZONA MORTA - conversor_joystick
//    0...4095 -> -255...+255, solto = 0
//    Solto nunca dá 2048 exato e fica variando, então
//    tudo entre -30 e +30 vira 0 (zona morta)
// ------------------------------------------------------

int conversor_joystick(int leitura) {
    int val = (leitura - 2047) * 255 / 2047;

    if (val > -30 && val < 30) {
        return 0;
    }
    return val;
}


// ------------------------------------------------------
// 2) FILA DOS DADOS DO JOYSTICK
//    A x_task e a y_task não fazem nada com x e y: só lê e MANDA
//    pra uma fila. Quem precisar dos valores (uart_task,
//    led_task...) recebe dessa fila.
//
//    Como vão 2 informações juntas (QUAL eixo + o VALOR),
//    a fila é de STRUCT: cada item da fila é um adc_t.
// ------------------------------------------------------

typedef struct adc {
    int axis;      // 0 = X, 1 = Y, 2 = click
    int val;       // -255 ... +255
} adc_t;

QueueHandle_t xQueueADC;    // criar na main: xQueueCreate(32, sizeof(adc_t))


// ------------------------------------------------------
// 3) MUTEX - a "chave" do ADC
//    A Pico tem UM ADC só. Com DUAS tasks lendo (x_task
//    e y_task), o scheduler pode trocar de task entre o
//    select e o read -> uma lê o canal da outra.
//    Solução: só usa o ADC quem estiver com a chave.
//
//    - declarar: global (abaixo)
//    - criar:    na main, antes das tasks: xSemaphoreCreateMutex()
//    - pegar:    xSemaphoreTake(xMutexADC, portMAX_DELAY);
//    - devolver: xSemaphoreGive(xMutexADC);
//
//    Regras:
//    - quem PEGA é quem DEVOLVE (sempre, senão trava tudo)
//    - segura a chave o MÍNIMO: só select + read
//    - mutex NUNCA em callback (só entre tasks)
//    - mesmas funções do semáforo, mas o mutex começa
//      "aberto": o primeiro take já pega a chave
// ------------------------------------------------------

SemaphoreHandle_t xMutexADC;


// ------------------------------------------------------
// 4) LER E MANDAR - x_task e y_task (igual lab 6)
//    Cada uma: pega a chave -> lê seu canal -> devolve
//    -> converte -> manda pra fila
// ------------------------------------------------------

void x_task(void *p) {

    adc_t dado;
    dado.axis = 0;                            // eixo X

    while (true) {

        xSemaphoreTake(xMutexADC, portMAX_DELAY);   // pega a chave
        adc_select_input(0);                        // canal 0 = GP26 = X
        int leitura = adc_read();                   // 0 ... 4095
        xSemaphoreGive(xMutexADC);                  // devolve a chave

        dado.val = conversor_joystick(leitura);     // -255 ... +255
        xQueueSend(xQueueADC, &dado, 0);

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}


void y_task(void *p) {

    adc_t dado;
    dado.axis = 1;                            // eixo Y

    while (true) {

        xSemaphoreTake(xMutexADC, portMAX_DELAY);   // pega a chave
        adc_select_input(1);                        // canal 1 = GP27 = Y
        int leitura = adc_read();                   // 0 ... 4095
        xSemaphoreGive(xMutexADC);                  // devolve a chave

        dado.val = conversor_joystick(leitura);     // -255 ... +255
        xQueueSend(xQueueADC, &dado, 0);

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}


// ======================================================
// TIMER E ALARM
// Mesmo uso do bare-metal, mas o callback (que é
// interrupção) NÃO seta flag: dá aviso num semáforo
// com ...FromISR, e uma task trata.
//
//  - timer: repete a cada X ms    (callback retorna true)
//  - alarm: dispara UMA vez em X ms (callback retorna 0)
//  - repeating_timer_t e alarm_id_t ficam LOCAIS na task
//    (regra 4.4), não globais
//  - cancelar: cancel_repeating_timer(&timer);
//              cancel_alarm(alarm);
// ======================================================

SemaphoreHandle_t xSemaphoreTimer;
SemaphoreHandle_t xSemaphoreAlarm;


bool timer_callback(repeating_timer_t *rt) {
    xSemaphoreGiveFromISR(xSemaphoreTimer, 0);
    return true;                 // true = continua repetindo
}


int64_t alarm_callback(alarm_id_t id, void *user_data) {
    xSemaphoreGiveFromISR(xSemaphoreAlarm, 0);
    return 0;                    // 0 = não repete
}


void timer_task(void *p) {

    repeating_timer_t timer;     // LOCAL
    add_repeating_timer_ms(500, timer_callback, NULL, &timer);

    while (true) {
        if (xSemaphoreTake(xSemaphoreTimer, portMAX_DELAY)) {
            // passaram 500 ms -> faz algo
        }
    }
}


void alarm_task(void *p) {

    alarm_id_t alarm = add_alarm_in_ms(2000, alarm_callback, NULL, false);   // LOCAL
    (void) alarm;                // guarda o id caso precise cancelar

    while (true) {
        if (xSemaphoreTake(xSemaphoreAlarm, portMAX_DELAY)) {
            // passaram 2000 ms (uma vez) -> faz algo
        }
    }
}


// ======================================================
// UART (terminal / Serial Monitor)
//  - mandar: printf("valor: %d\n", x);   só em TASK, nunca
//    em callback. Com o Python mouse ligado: SEM printf
//  - ler: getchar_timeout_us(0) lê 1 caractere sem travar;
//    se ninguém digitou, devolve PICO_ERROR_TIMEOUT
//
//  PRA ESCREVER NO SERIAL MONITOR (VS Code):
//  1) Port: escolhe a COM da Pico (ex: COM3); não
//     aparece? clica no ↻ do lado
//  2) Baud rate: 115200
//  3) Start Monitoring
//  4) digita no campo de baixo ("Type in a message...")
//     e aperta Enter
//  - Line ending LF pode deixar: manda um '\n' depois,
//    o código ignora
//  - a COM só abre num programa por vez: fecha o Python
//    mouse antes (e vice-versa)
//
//  CONVERTER O CARACTERE EM NÚMERO
//  Em C caractere é número (tabela ASCII):
//    '0' = 48 | '1' = 49 | '2' = 50 ...
//  Digitou 1 -> getchar devolve 49, não 1. Pra virar 1:
//    int id = c - '0';   // jeito 1: '0' com ASPAS SIMPLES = 48
//    int id = c - 48;    // jeito 2: mesma coisa, com o número direto
//  - aspas SIMPLES '0' = 1 caractere (número 48)
//  - aspas DUPLAS  "0" = string (texto) -> c - "0" dá ERRO
//  - (int) c NÃO converte: continua 49 (só muda o tipo)
//  - atoi("123") só serve pra string, não pra 1 caractere
// ======================================================

void terminal_task(void *p) {

    while (true) {

        int c = getchar_timeout_us(0);       // tenta ler 1 caractere

        if (c != PICO_ERROR_TIMEOUT) {       // chegou algo
            if (c == 'r') {
                printf("digitou r\n");       // faz algo com o comando
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10));       // olha o teclado a cada 10 ms
    }
}


// ======================================================
// MAIN
// ======================================================

int main() {

    stdio_init_all();


    // ==================================================
    // SEMÁFOROS (criar ANTES da IRQ e das tasks!)
    // ==================================================

    xSemaphoreBtn = xSemaphoreCreateBinary();
    xSemaphoreTimer = xSemaphoreCreateBinary();
    xSemaphoreAlarm = xSemaphoreCreateBinary();


    // ==================================================
    // MUTEX (criar ANTES das tasks!)
    // ==================================================

    xMutexADC = xSemaphoreCreateMutex();


    // ==================================================
    // FILAS (criar ANTES da IRQ e das tasks!)
    // ==================================================

    xQueueNum = xQueueCreate(10, sizeof(int));
    xQueueADC = xQueueCreate(32, sizeof(adc_t));   // cada item é um adc_t (eixo + valor)


    // ==================================================
    // BOTÕES (pull-up + IRQ na borda de descida e subida)
    // ==================================================

    gpio_init(BTN_B);
    gpio_set_dir(BTN_B, GPIO_IN);
    gpio_pull_up(BTN_B);
    gpio_set_irq_enabled_with_callback(BTN_B, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true, &btn_callback);

    gpio_init(BTN_G);
    gpio_set_dir(BTN_G, GPIO_IN);
    gpio_pull_up(BTN_G);
    gpio_set_irq_enabled(BTN_G, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true);

    gpio_init(BTN_R);
    gpio_set_dir(BTN_R, GPIO_IN);
    gpio_pull_up(BTN_R);
    gpio_set_irq_enabled(BTN_R, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true);


    // ==================================================
    // LED RGB (catodo comum: 1 = acende, 0 = apaga)
    // ==================================================

    gpio_init(RGB_R);
    gpio_set_dir(RGB_R, GPIO_OUT);
    gpio_put(RGB_R, 0);

    gpio_init(RGB_G);
    gpio_set_dir(RGB_G, GPIO_OUT);
    gpio_put(RGB_G, 0);

    gpio_init(RGB_B);
    gpio_set_dir(RGB_B, GPIO_OUT);
    gpio_put(RGB_B, 0);


    // ==================================================
    // 3 LEDs SIMPLES (1 = acende, 0 = apaga)
    // ==================================================

    gpio_init(LED_R);
    gpio_set_dir(LED_R, GPIO_OUT);
    gpio_put(LED_R, 0);

    gpio_init(LED_G);
    gpio_set_dir(LED_G, GPIO_OUT);
    gpio_put(LED_G, 0);

    gpio_init(LED_B);
    gpio_set_dir(LED_B, GPIO_OUT);
    gpio_put(LED_B, 0);

    // --------------------------------------------------
    // ALTERNATIVA: LED COM PWM (brilho de 0 a 255)
    //
    // QUANDO USAR CADA UMA:
    //  - gpio_init (acima): cor só LIGA ou DESLIGA.
    //    Usa: gpio_put(RGB_R, 1) / gpio_put(RGB_R, 0)
    //    -> "acende vermelho", "troca de cor", 8 cores
    //
    //  - PWM (abaixo): cor com BRILHO variável.
    //    Usa: pwm_set_gpio_level(RGB_R, 0 ... 255)
    //    -> enunciado fala em brilho, intensidade,
    //       "LED PWM", fade, "quanto mais inclina mais forte",
    //       ou cores misturadas (laranja, rosa...)
    //
    // Cada PINO funciona de UM jeito só: ou gpio_init ou
    // PWM. Por isso está comentado - pra usar, TROCA o
    // bloco gpio_init daquela cor por este. Dá pra misturar
    // (ex: só o vermelho em PWM, verde/azul com gpio_put).
    //
    // gpio_set_function(RGB_R, GPIO_FUNC_PWM);              // pino passa a ser do PWM
    // pwm_set_wrap(pwm_gpio_to_slice_num(RGB_R), 255);      // escala de 0 a 255
    // pwm_set_enabled(pwm_gpio_to_slice_num(RGB_R), true);  // liga o PWM
    // pwm_set_gpio_level(RGB_R, 0);                         // começa apagado
    //
    // Brilho pelo joystick: pwm_set_gpio_level(RGB_R, abs(x));
    // (abs precisa de #include <stdlib.h>)
    // --------------------------------------------------


    // ==================================================
    // JOYSTICK - ADC
    // ==================================================

    adc_init();
    adc_gpio_init(JOY_X);
    adc_gpio_init(JOY_Y);


    // ==================================================
    // TASKS
    // ==================================================

    xTaskCreate(pisca_task, "Pisca", 4096, NULL, 1, NULL);
    xTaskCreate(btn_task, "BTN", 4096, NULL, 1, NULL);
    xTaskCreate(envia_task, "Envia", 4096, NULL, 1, NULL);
    xTaskCreate(recebe_task, "Recebe", 4096, NULL, 1, NULL);
    xTaskCreate(x_task, "X", 4096, NULL, 1, NULL);
    xTaskCreate(y_task, "Y", 4096, NULL, 1, NULL);
    xTaskCreate(timer_task, "Timer", 4096, NULL, 1, NULL);
    xTaskCreate(alarm_task, "Alarm", 4096, NULL, 1, NULL);
    xTaskCreate(terminal_task, "Terminal", 4096, NULL, 1, NULL);


    // ==================================================
    // RTOS
    // ==================================================

    vTaskStartScheduler();

    while (true) {
    }

    return 0;
}