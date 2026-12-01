#include <cstring>
#include <cstdint>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_http_server.h"
#include "nvs_flash.h"
#include "storage.h"
#include "webpage.h"
#include "secrets.h"


static constexpr char TAG[] = "DIAGNOSTICS";
static constexpr uart_port_t UART = UART_NUM_1;

static void uartTask(void*) {
    std::string line; line.reserve(128); bool overflow=false;
    uint8_t buf[256];
    TickType_t lastSyncRequest = xTaskGetTickCount();

    for(;;){
        TickType_t now = xTaskGetTickCount();
        if(now - lastSyncRequest >= pdMS_TO_TICKS(5000)){
            size_t written = uart_write_bytes(UART,"PING\n",5);
            if(written != 5)ESP_LOGW(TAG,"UART PING write failed: %u bytes",static_cast<unsigned>(written));
            lastSyncRequest = now;
        }

        int n=uart_read_bytes(UART,buf,sizeof(buf),pdMS_TO_TICKS(50));
        for(int i=0;i<n;++i){char c=char(buf[i]);
            if(c=='\n'){
                if(!overflow&&!line.empty()){
                    ESP_LOGI(TAG,"UART RX: %s",line.c_str());
                    if(line=="PING"||line=="STM32:PING"){
                        ESP_LOGD(TAG,"STM32 ping frame ignored");
                    }else if(line=="PONG"||line=="STM32:PONG"||
                             line.rfind("PONG",0)==0||line.rfind("STM32:PONG",0)==0){
                        storage_note_stm32_online();
                        ESP_LOGI(TAG,"STM32 heartbeat received");
                    }else{
                        storage_save(line);
                        storage_note_stm32_online();
                    }
                }
                if(overflow)storage_note_lost();
                line.clear();overflow=false;
            }
            else if(c!='\r'&&!overflow){if(line.size()<128)line+=c;else overflow=true;}
        }
    }
}
static esp_err_t root(httpd_req_t* req){httpd_resp_set_type(req,"text/html; charset=utf-8");return httpd_resp_send(req,webpage,HTTPD_RESP_USE_STRLEN);}
static bool check(esp_err_t err,const char* what){if(err==ESP_OK)return true;ESP_LOGE(TAG,"%s: %s",what,esp_err_to_name(err));return false;}
static bool startServer(){
    httpd_config_t cfg=HTTPD_DEFAULT_CONFIG();cfg.stack_size=12288;httpd_handle_t server=nullptr;
    if(!check(httpd_start(&server,&cfg),"HTTP start"))return false;
    httpd_uri_t routes[6]{};
    routes[0].uri="/";routes[0].method=HTTP_GET;routes[0].handler=root;
    routes[1].uri="/days";routes[1].method=HTTP_GET;routes[1].handler=handleDays;
    routes[2].uri="/records";routes[2].method=HTTP_GET;routes[2].handler=handleRecords;
    routes[3].uri="/fix";routes[3].method=HTTP_POST;routes[3].handler=handleFix;
    routes[4].uri="/clear";routes[4].method=HTTP_POST;routes[4].handler=handleClear;
    routes[5].uri="/export";routes[5].method=HTTP_GET;routes[5].handler=handleExport;
    for(auto& route:routes)if(!check(httpd_register_uri_handler(server,&route),"HTTP route")){httpd_stop(server);return false;}
    return true;
}
static void wifiEvent(void*,esp_event_base_t base,int32_t id,void* data){
    if(base==WIFI_EVENT&&(id==WIFI_EVENT_STA_START||id==WIFI_EVENT_STA_DISCONNECTED)){
        check(esp_wifi_connect(),"WiFi connect");
    }else if(base==IP_EVENT&&id==IP_EVENT_STA_GOT_IP){
        auto* event=static_cast<ip_event_got_ip_t*>(data);
        ESP_LOGI(TAG,"Website: http://" IPSTR,IP2STR(&event->ip_info.ip));
        static bool ntpStarted=false;
        if(!ntpStarted){esp_sntp_config_t cfg=ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");ntpStarted=check(esp_netif_sntp_init(&cfg),"SNTP init");}
    }
}
static bool startWifi(){
    if(!check(esp_netif_init(),"netif")||!check(esp_event_loop_create_default(),"event loop"))return false;
    if(!esp_netif_create_default_wifi_sta())return false;
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
    if(!check(esp_wifi_init(&init),"WiFi init")||!check(esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,wifiEvent,nullptr),"WiFi event")||!check(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,wifiEvent,nullptr),"IP event"))return false;
    wifi_config_t cfg{};
    if(strlen(SSID)>sizeof(cfg.sta.ssid)||strlen(PASSWORD)>=sizeof(cfg.sta.password))return false;
    memcpy(cfg.sta.ssid,SSID,strlen(SSID));memcpy(cfg.sta.password,PASSWORD,strlen(PASSWORD));
    return check(esp_wifi_set_mode(WIFI_MODE_STA),"WiFi mode")&&check(esp_wifi_set_config(WIFI_IF_STA,&cfg),"WiFi config")&&check(esp_wifi_start(),"WiFi start");
}
extern "C" void app_main(){
    if (!storage_init()) return;
    uart_config_t uart{};uart.baud_rate=115200;uart.data_bits=UART_DATA_8_BITS;uart.parity=UART_PARITY_DISABLE;uart.stop_bits=UART_STOP_BITS_1;uart.flow_ctrl=UART_HW_FLOWCTRL_DISABLE;uart.source_clk=UART_SCLK_DEFAULT;
    if(!check(uart_param_config(UART,&uart),"UART config")||!check(uart_set_pin(UART,17,18,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE),"UART pins")||!check(uart_driver_install(UART,8192,0,0,nullptr,0),"UART install"))return;
    if(xTaskCreate(uartTask,"uart_rx",8192,nullptr,5,nullptr)!=pdPASS){ESP_LOGE(TAG,"UART task failed");return;}
    ESP_LOGI(TAG,"UART READY: RX=18 TX=17 115200 8N1");
    if(!check(nvs_flash_init(),"NVS init (not erased automatically)"))return;
    if(!startWifi()){ESP_LOGE(TAG,"WiFi startup failed");return;}
    startServer();
}
