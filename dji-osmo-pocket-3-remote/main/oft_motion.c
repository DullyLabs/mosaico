#include "oft_motion.h"
#include "../../common/device.h"
#include "oft_haptic.h"
#include "oft_bmi_delay.h"
#include "bmi270.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include <math.h>
#include <stdatomic.h>
#include <string.h>

static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static oft_motion_snapshot_t view;
static oft_haptic_pattern_t haptic;
static int64_t head_ack_started;
static bool haptic_running;
static atomic_bool imu_active;
static TaskHandle_t motion_task;
static bool head_ack_at(int64_t started,int64_t now)
{return started&&now>=started&&now-started<150000&&(now-started)%100000<50000;}
static bool head_ack_on(int64_t now){return head_ack_at(head_ack_started,now);}
static bmi270_handle_t *imu;
static const char *TAG="oft_motion";
static esp_timer_handle_t haptic_timer;
/* Only on a change: board.c's tick under the finger uses the same motor. */
static void drive(bool on){if(on!=view.motor_on){gpio_set_level(8,on);view.motor_on=on;}}
static void start_haptic_timer(void)
{
    if(haptic_timer&&!haptic_running){haptic_running=true;esp_timer_start_periodic(haptic_timer,2000);}
}
static void haptic_tick(void *unused)
{
    (void)unused;int64_t now=esp_timer_get_time();
    bool stop=false;
    portENTER_CRITICAL(&mux);
    bool ack=head_ack_started&&now>=head_ack_started&&now-head_ack_started<150000;
    if(!ack)head_ack_started=0;
    bool out=oft_haptic_output(&haptic,now)||head_ack_on(now);
    drive(out);
    if(!ack&&!haptic.active&&haptic_running){haptic_running=false;stop=true;}
    portEXIT_CRITICAL(&mux);
    if(!stop)return;
    esp_timer_stop(haptic_timer);
    /* A request between the two found the timer still running, and left it to this. */
    portENTER_CRITICAL(&mux);bool again=haptic.active||head_ack_started;if(again)haptic_running=true;portEXIT_CRITICAL(&mux);
    if(again)esp_timer_start_periodic(haptic_timer,2000);
}
void oft_motion_snapshot(oft_motion_snapshot_t *out){portENTER_CRITICAL(&mux);*out=view;portEXIT_CRITICAL(&mux);}
void oft_motion_set_active(bool active)
{
    atomic_store(&imu_active,active);
    if(active&&motion_task)xTaskNotifyGive(motion_task);
}
void oft_motion_haptic(bool on)
{
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&mux);oft_haptic_request(&haptic,on,now);
    if(!on)drive(head_ack_on(now));
    portEXIT_CRITICAL(&mux);
    if(on)start_haptic_timer();
}
void oft_motion_head_ack(bool start)
{
    portENTER_CRITICAL(&mux);head_ack_started=start?esp_timer_get_time():0;
    if(!start)drive(false);
    portEXIT_CRITICAL(&mux);
    if(start)start_haptic_timer();
}
static void task(void *unused)
{
    (void)unused;
    bmi270_driver_config_t driver={.addr=0x69,.interface=BMI270_USE_I2C,.i2c_bus=board_i2c()};
    esp_err_t init_error=bmi270_create(&driver,&imu);
    bool imu_ok=init_error==ESP_OK;
    uint8_t id=0;
    if(imu_ok){init_error=bmi270_get_chip_id(imu,&id);
        if(init_error==ESP_OK&&id!=BMI270_CHIP_ID)init_error=ESP_ERR_NOT_FOUND;
        imu_ok=init_error==ESP_OK;}
    bmi270_config_t cfg={.acce_odr=BMI270_ACC_ODR_100_HZ,.acce_range=BMI270_ACC_RANGE_4_G,.gyro_odr=BMI270_GYR_ODR_100_HZ,.gyro_range=BMI270_GYR_RANGE_500_DPS};
    if(imu_ok){init_error=bmi270_start(imu,&cfg);imu_ok=init_error==ESP_OK;}
    portENTER_CRITICAL(&mux);view.imu_ok=imu_ok;portEXIT_CRITICAL(&mux);
    ESP_LOGI(TAG,"IMU=%d id=%02x error=0x%x",imu_ok,id,(unsigned)init_error);
    if(!imu_ok){for(;;)ulTaskNotifyTake(pdTRUE,portMAX_DELAY);}
    oft_quat_t q=oft_quat_identity();float sum[3]={0},bias[3]={0};unsigned still=0;bool calibrated=false,orientation_ready=false;
    unsigned epoch=0;
    int64_t last=0;TickType_t tick=xTaskGetTickCount();
    for(;;){
        /* Once calibrated, sleep completely until Tilt mode is actually enabled. */
        if(calibrated&&!atomic_load(&imu_active)){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            orientation_ready=false;epoch++;last=0;tick=xTaskGetTickCount();
            continue;
        }
        int64_t now=esp_timer_get_time();
        portENTER_CRITICAL(&mux);bool motor=view.motor_on;portEXIT_CRITICAL(&mux);
        float a[3],g[3];
        if(bmi270_get_acce_data(imu,&a[0],&a[1],&a[2])==ESP_OK&&
           bmi270_get_gyro_data(imu,&g[0],&g[1],&g[2])==ESP_OK){
            now=esp_timer_get_time();float an=hypotf(hypotf(a[0],a[1]),a[2]),gn=hypotf(hypotf(g[0],g[1]),g[2]);
            if(!calibrated){
                if(!motor&&fabsf(an-1)<.06f&&gn<1){for(unsigned i=0;i<3;i++)sum[i]+=g[i];still++;}
                else{still=0;memset(sum,0,sizeof(sum));}
                if(still>=200){
                    for(unsigned i=0;i<3;i++)bias[i]=sum[i]/still;
                    calibrated=true;orientation_ready=oft_orientation_from_gravity(a,&q);last=now;
                }
            }else if(!orientation_ready){
                orientation_ready=oft_orientation_from_gravity(a,&q);
            }else if(last){float corrected[3];for(unsigned i=0;i<3;i++)corrected[i]=g[i]-bias[i];
                if(!oft_orientation_step(&q,corrected,a,(now-last)/1e6f)){
                    orientation_ready=false;epoch++;
                }
            }
            last=now;
            portENTER_CRITICAL(&mux);view.bias_ready=calibrated;view.orientation_ready=orientation_ready;view.orientation_epoch=epoch;
            view.orientation=q;view.sample_us=now;portEXIT_CRITICAL(&mux);
        }else{
            if(orientation_ready)epoch++;
            orientation_ready=false;
            portENTER_CRITICAL(&mux);view.orientation_ready=false;view.orientation_epoch=epoch;portEXIT_CRITICAL(&mux);
        }
        vTaskDelayUntil(&tick,pdMS_TO_TICKS(10)>0?pdMS_TO_TICKS(10):1);
    }
}
esp_err_t oft_motion_start(void)
{
    if(!board_i2c())return ESP_ERR_INVALID_STATE;
    const esp_timer_create_args_t timer={.callback=haptic_tick,.name="oft_haptic",.skip_unhandled_events=true};
    esp_err_t rc=esp_timer_create(&timer,&haptic_timer);if(rc!=ESP_OK)return rc;
    if(xTaskCreatePinnedToCoreWithCaps(task,"oft_motion",6144,NULL,6,&motion_task,0,
            MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_DMA)!=pdPASS){
        esp_timer_delete(haptic_timer);return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
void oft_motion_stop(void)
{
    /* The sensor stays powered through deep sleep and the home remote. Its driver's own stop leaves it
       half awake; a soft reset (0xB6 to CMD, 0x7E) puts it back into the suspend it powers on in. */
    if(haptic_timer){esp_timer_stop(haptic_timer);haptic_running=false;}
    portENTER_CRITICAL(&mux);drive(false);portEXIT_CRITICAL(&mux);
    i2c_master_dev_handle_t device;
    const i2c_device_config_t config={.dev_addr_length=I2C_ADDR_BIT_LEN_7,.device_address=0x69,.scl_speed_hz=400000};
    if(!board_i2c()||i2c_master_bus_add_device(board_i2c(),&config,&device)!=ESP_OK)return;
    const uint8_t reset[]={0x7e,0xb6};
    esp_err_t error=i2c_master_transmit(device,reset,sizeof(reset),50);
    if(error!=ESP_OK)ESP_LOGW(TAG,"stop: 0x%x",(unsigned)error);
    i2c_master_bus_rm_device(device);
}
