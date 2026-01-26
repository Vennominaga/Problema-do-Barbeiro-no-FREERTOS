#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <limits.h>
#include <stdbool.h>
#include <pico/stdlib.h>
#include "hardware/i2c.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "inc/ButtonPi.h"
#include "inc/ssd1306.h"

#define I2C_PORT i2c1
#define I2C_SDA 6
#define I2C_SCL 7
/*Estrutura de Dados do Cliente*/
typedef struct{
	bool is_vip;
	TickType_t tempo_chegada; 
	TickType_t tempo_atendimento;
	SemaphoreHandle_t sem_atendimento;
}cliente_t;
 struct render_area frame_area = {
        start_column : 0,
        end_column : ssd1306_width - 1,
        start_page : 0,
        end_page : ssd1306_n_pages - 1
    };

/*Variaveis Globais*/
QueueHandle_t fila_normais;
QueueHandle_t fila_vips;
SemaphoreHandle_t sem_atendimento;
SemaphoreHandle_t mutex;

TaskHandle_t xTaskA_Handle = NULL;
TaskHandle_t xTaskBarbeiro_Handle = NULL;
bool barbeiro_dormindo = true;

uint8_t  cadeiras_normais_livres = 3;
bool cadeira_vip_livre = true;


uint8_t vip_consecutivos = 0;
const uint8_t MAX_VIP_CONSECUTIVOS = 1;
uint8_t ssd[ssd1306_buffer_length];

/*Variaveis Para Estatistica*/
TickType_t tempo_total_espera_vip = 0;
TickType_t tempo_total_espera_normais = 0;
uint32_t clientes_normais_atendidos = 0;
uint32_t clientes_vips_atendidos = 0;
uint32_t clientes_normais_nao_atendidos = 0;
uint32_t clientes_vips_nao_atendidos = 0;
int clientes_atendidos = 0;
int clientes_perdidos = 0;


/*Protótipos das Funções */
void vTaskBarbeiro(void *pvParameters);
void vTaskCliente(void *pvParameters);
void CriarCliente(bool);
void CalcularEstatisticas(void);


void ButtonCallbackCalcularEstatisticas(void)
{
	CalcularEstatisticas();
}

void ButtonCallbackGeradorClienteNormal(void)
{
 	CriarCliente(false);
}

void ButtonCallbackGeradorClienteVip(void)
{
	CriarCliente(true);
}
void vTaskCliente(void *pvParameters)
{
	cliente_t *cliente = (cliente_t*)pvParameters;
	printf("Alguem abriu a Porta da Barbearia...\n");

	if(cliente->is_vip)
	{
		printf("[CHEGADA]: Um Cliente VIP chegou ...\n");
		printf("[CLIENTE VIP]: Verifica se ha Cadeira Vip esta Disponivel\n");
		xSemaphoreTake(mutex,portMAX_DELAY);

		if(cadeira_vip_livre)
		{
			cadeira_vip_livre = false;
			xSemaphoreGive(mutex);
			/*Como há espaço o Cliente Vip senta na Cadeira Vip*/
			printf("[CLIENTE VIP]: Encontrou espaco e esta sentando ..\n");
			xQueueSend(fila_vips,&cliente,0);
			if(barbeiro_dormindo)
			{
				printf("[CLINTE VIP] Verifica que o Barbeiro esta Dormindo e acorda ele \n");
				xTaskNotify(xTaskBarbeiro_Handle,1,eNoAction);
			}else printf("[CLIENTE VIP] Verifica que o Barbeiro ja esta acordado e vai para fila aguardar sua vez\n");
		}else{
			xSemaphoreGive(mutex);
			printf("[SAIDA]: VIP vai embora - Cadeira Vip Ocupada\n");
			clientes_vips_nao_atendidos++;
			vSemaphoreDelete(cliente->sem_atendimento);
			vPortFree(cliente);
			vTaskDelete(NULL);
		}

	}else{
		printf("[CHEGADA]: Cliente NORMAL chegou ...\n");
		printf("[CLIENTE NORMAL]: Verifica se ha Cadeira Normal  Disponivel\n");
		xSemaphoreTake(mutex,portMAX_DELAY);
		if(cadeiras_normais_livres > 0)
		{
			printf("[CLIENTE NORMAL]: Encontrou Cadeira Normal Disponivel\n");
			cadeiras_normais_livres--;
			xSemaphoreGive(mutex);

			xQueueSend(fila_normais,&cliente,0);

			if(barbeiro_dormindo)
			{
				printf("[CLIENTE NORMAL]: Verifica que Barbeiro esta dormindo e acorda ele\n");
				xTaskNotify(xTaskBarbeiro_Handle,1,eNoAction);
			}else{
				printf("[CLIENTE NORMAL]: Verifica que o Barbeiro ja esta acordado e apenas aguarda sua vez na Fila\n");

			}

		}else{
			xSemaphoreGive(mutex);
			printf("[SAIDA]: Cliente NORMAL foi embora, pois nao havia Cadeiras Normais Livres\n");
			clientes_normais_nao_atendidos++;
			vSemaphoreDelete(cliente->sem_atendimento);
			vPortFree(cliente);
			vTaskDelete(NULL);
		}
	}

	if(xSemaphoreTake(cliente->sem_atendimento,pdMS_TO_TICKS(30000)))
	{
		printf("[SAIDA]: Cliente %s  foi Atendido e saiu Feliz\n",cliente->is_vip ? "VIP":"NORMAL");
		
	}else{
		printf("[SAIDA]: Cliente Desistiu de Esperar e saiu \n");
		/*FALTA CONTABILIZAR ESSE CLIENTE QUE DESITIU DE ESPERAR NOS CONTADORES DE CLIENTES NAO ATENDIDOS*/
	}

	vSemaphoreDelete(cliente->sem_atendimento);
	vPortFree(cliente);
	vTaskDelete(NULL);

}
// Task do Barbeiro
void vTaskBarbeiro(void *pvParameters) {
    uint32_t ulNotificationValue;
    cliente_t *cliente;
    
    //printf("Barbeiro iniciou trabalho! (Máximo %d VIPs consecutivos)\n", MAX_VIP_CONSECUTIVOS);
    
    while(1) {
        // Verifica se pode atender VIP (não excedeu o limite consecutivo)
        if (vip_consecutivos < MAX_VIP_CONSECUTIVOS && 
            xQueueReceive(fila_vips, &cliente, 0) == pdTRUE) {
            barbeiro_dormindo = false;
           if(uxQueueMessagesWaiting(fila_normais) > 0){
            vip_consecutivos++; // Incrementa contador de VIPs consecutivos 
	    printf("[BARBEIRO] Tem Pena do Cliente NORMAL e o comeca a contabilizar os Clientes Vips Consecutivos (%d)!!! :)\n",vip_consecutivos);		
	   }
	   else{ printf("[BARBEIRO]: Olha a Fila Normal e Verifica que nao tem Ninguem,portanto nao precisa mandar ninguem esperar a prioridade\n");} 
            // Registra hora do atendimento e calcula tempo de espera
            cliente->tempo_atendimento = xTaskGetTickCount();
            TickType_t tempo_espera = cliente->tempo_atendimento - cliente->tempo_chegada;
            
            // Atualiza estatísticas de tempo para VIPs
            tempo_total_espera_vip += tempo_espera;
            clientes_vips_atendidos++;
            
            printf("[BARBEIRO] Atendendo VIP (espera: %lu ms)\n",tempo_espera * portTICK_PERIOD_MS);
            
            cadeira_vip_livre = 1; // Libera a cadeira VIP
            
            // Simula tempo de corte (2-4 segundos)
            vTaskDelay(pdMS_TO_TICKS(2000 + (rand() % 4000)));
	    printf("[BARBEIRO] Termina o Corte do Cliente  %s\n",cliente->is_vip ? "VIP":"NORMAL");

            
            // Notifica o cliente que foi atendido
            xSemaphoreGive(cliente->sem_atendimento);
            clientes_atendidos++;
        } 
        // Se não há VIPs ou excedeu o limite, verifica clientes normais
        else if (xQueueReceive(fila_normais, &cliente, 0) == pdTRUE) {
            vip_consecutivos = 0; // Reseta contador de VIPs consecutivos
            barbeiro_dormindo= false;
            
            // Registra hora do atendimento e calcula tempo de espera
            cliente->tempo_atendimento = xTaskGetTickCount();
            TickType_t tempo_espera = cliente->tempo_atendimento - cliente->tempo_chegada;
            
            // Atualiza estatísticas de tempo para normais
            tempo_total_espera_normais += tempo_espera;
            clientes_normais_atendidos++;
            
            printf("[BARBEIRO] Atendendo Normal(espera: %lu ms)\n",tempo_espera * portTICK_PERIOD_MS);
            
            // Libera uma cadeira normal
            xSemaphoreTake(mutex, portMAX_DELAY);
            cadeiras_normais_livres++;
            xSemaphoreGive(mutex);
            
            // Simula tempo de corte (3-5 segundos)
            vTaskDelay(pdMS_TO_TICKS(3000 + (rand() % 5000)));
            printf("[BARBEIRO] Termina o Corte do Cliente  %s\n",cliente->is_vip ? "VIP":"NORMAL");
            
            // Notifica o cliente que foi atendido
            xSemaphoreGive(cliente->sem_atendimento);
            clientes_atendidos++;
        }
        else {
            // Não há clientes - barbeiro dorme
            printf("[BARBEIRO] Dormindo...\n");
            barbeiro_dormindo = true;
            //xSemaphoreTake(sem_barbeiro, portMAX_DELAY);
            xTaskNotifyWait(0,0,&ulNotificationValue,portMAX_DELAY);
            printf("[BARBEIRO] Acordou!\n");
        }
        
       
    }
}


void CriarCliente(bool is_vip)
{
	//printf("Chegou um Cliente...\n ");
	cliente_t *cliente = (cliente_t *)pvPortMalloc(sizeof(cliente_t));
	cliente->is_vip = is_vip;
	cliente->tempo_chegada = xTaskGetTickCount();
	cliente->tempo_atendimento = 0;
	cliente->sem_atendimento = xSemaphoreCreateBinary();

	xTaskCreate(vTaskCliente,(is_vip) ? "Cliente VIP" : "Cliente Normal",4096,(void*)cliente,5,NULL);
}

void CalcularEstatisticas(void)
{
 	// zera o display inteiro
    	uint8_t ssd[ssd1306_buffer_length];
    	memset(ssd, 0, ssd1306_buffer_length);
    	render_on_display(ssd, &frame_area);
    	
	char buffer[128];
	//ssd1306_draw_string(ssd, 0, 0,"Estatisticas");

//	printf("Atendidos: %d  Perdidos: %d \n",clientes_atendidos,clientes_perdidos);

//	printf("Mensagem de Estatisticas Informa que:\n");
	if(clientes_vips_atendidos > 0)
	{
		double tempo_medio_vip_ms = (double)(tempo_total_espera_vip *portTICK_PERIOD_MS)/clientes_vips_atendidos;
		 snprintf(buffer, sizeof(buffer), "T.M.V %.0f ms", tempo_medio_vip_ms);
		 ssd1306_draw_string(ssd, 0, 5, buffer);
		// ssd1306_draw_string(ssd, 0, 20, "Hello");

	}
	if(clientes_normais_atendidos >0)
	{
		double tempo_medio_normal_ms = (double)(tempo_total_espera_normais*portTICK_PERIOD_MS)/clientes_normais_atendidos;
		snprintf(buffer,sizeof(buffer),"T.M.N %.0f ms",tempo_medio_normal_ms);
		ssd1306_draw_string(ssd,0,20,buffer);
	}

	render_on_display(ssd, &frame_area);


}

int main()
{
	

	stdio_init_all();

	// I2C Initialisation. Using it at 400Khz.
 	i2c_init(I2C_PORT, 400*1000);

 	gpio_set_function(I2C_SDA, GPIO_FUNC_I2C);
  	gpio_set_function(I2C_SCL, GPIO_FUNC_I2C);
 	gpio_pull_up(I2C_SDA);
 	gpio_pull_up(I2C_SCL);


	ssd1306_init();

	   // Preparar área de renderização para o display (ssd1306_width pixels por ssd1306_n_pages páginas)
   
    calculate_render_area_buffer_length(&frame_area);

    // zera o display inteiro
    memset(ssd, 0, ssd1306_buffer_length);
    render_on_display(ssd, &frame_area);


 	printf("BARBEARIA ESTA ABERTA \n");
	xTaskCreate(vTaskBarbeiro,"Barbeiro",4096,NULL,2,&xTaskBarbeiro_Handle);

	fila_normais = xQueueCreate(3,sizeof(cliente_t*));
	fila_vips = xQueueCreate(1,sizeof(cliente_t*));

	mutex = xSemaphoreCreateMutex();
	ButtonPi btn0;
	ButtonPi btn1;
	ButtonPi btn4;

	ButtonPi_init(&btn0,0);
	ButtonPi_attach_callback(&btn0,ButtonCallbackGeradorClienteNormal);
	ButtonPi_init(&btn1,1);
	ButtonPi_attach_callback(&btn1,ButtonCallbackGeradorClienteVip);
	ButtonPi_init(&btn4,4);
	ButtonPi_attach_callback(&btn4,ButtonCallbackCalcularEstatisticas);

	vTaskStartScheduler();

	
	while(1)
	{
		printf("OCORREU UM ERRO");
	}
	
	return -1;
}
