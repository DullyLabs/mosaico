#include "oft_video.h"
#include "oft_video_policy.h"
extern "C" {
#include "../../common/device.h"
#include "oft_media.h"
#include "oft_udp.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
}
#include "wels/codec_api.h"
#include <atomic>
#include <cstdio>
#include <cstring>

static constexpr size_t AU_CAP=262144,QUEUED_CAP=1024*1024;
static constexpr unsigned DW=OFT_VIDEO_WIDTH,DH=OFT_VIDEO_HEIGHT,RGB_BYTES=DW*DH*2,PKT_SLOTS=128,UNIT_SLOTS=64;
struct Packet {int64_t at;uint16_t size;uint8_t bytes[1472];};
struct Unit {uint8_t *data;size_t size;int64_t at;unsigned epoch;bool idr,kept;};
static QueueHandle_t packets,units;
static StaticQueue_t packet_control,unit_control;
static StaticSemaphore_t image_control;
static SemaphoreHandle_t image_lock;
static uint8_t *packet_storage;
static uint8_t unit_storage[UNIT_SLOTS*sizeof(Unit)];
static std::atomic<bool> accepting{false},reassembly_reset{false},visible{false},left{false},wanted{false},skipped_p{false};
static std::atomic<unsigned> epoch{1},queued_bytes{0};
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static struct {
    bool ready;
    uint16_t width,height;
    int decoder_result;
    unsigned decode_errors;
    uint32_t last_idr_generation;
    int64_t last_frame_us,last_idr_source_us,lost_idr_source_us;
    char detail[64],codec_error[128];
} state;
static uint16_t *published;
static uint32_t image_generation;
static const char *TAG="oft_video";
static unsigned refresh_remaining,refresh_interval=5000,missed_picture;
static bool recovering;
static std::atomic<unsigned> answered{0};
static int64_t refresh_due,refresh_wait;
static uint32_t refresh_generation,refresh_request_count;
static std::atomic<TaskHandle_t> refresh_task{nullptr};
static bool gui_refresh,previous_visible;

static void wake_refresh(){TaskHandle_t t=refresh_task.load();if(t)xTaskNotifyGive(t);}
static void want_idr(){if(!wanted.exchange(true))wake_refresh();}
static void detail(const char *s)
{
    portENTER_CRITICAL(&mux);bool changed=strcmp(state.detail,s);snprintf(state.detail,sizeof(state.detail),"%s",s);portEXIT_CRITICAL(&mux);
    if(changed)ESP_LOGI(TAG,"%s",s);
}
static void lost_idr(int64_t at)
{portENTER_CRITICAL(&mux);if(at>state.lost_idr_source_us)state.lost_idr_source_us=at;portEXIT_CRITICAL(&mux);}
static void give_up(const Unit &u)
{unsigned e=u.epoch;if(epoch.compare_exchange_strong(e,e+1)&&u.idr)lost_idr(u.at);}
static bool refresh_success(const oft_udp_snapshot_t &u,uint32_t idr_gen,int64_t idr_src,unsigned requests,uint32_t generation)
{return u.state==OFT_UDP_READY&&u.keyframe_requests>requests&&u.keyframe_replies==u.keyframe_requests&&idr_gen!=generation&&idr_src>u.keyframe_sent_us;}
static bool recover_missing(const oft_udp_snapshot_t &u,uint32_t idr_gen,int64_t idr_src,int64_t lost,
    unsigned requests,uint32_t generation,bool gui,unsigned missed,int64_t age)
{
    return gui&&oft_video_ask_again(age,missed,lost>u.keyframe_sent_us)&&u.state==OFT_UDP_READY&&
        u.keyframe_requests>requests&&u.keyframe_replies==u.keyframe_requests&&
        !refresh_success(u,idr_gen,idr_src,requests,generation);
}
static bool begin_refresh(unsigned interval_ms)
{
    if(interval_ms&&interval_ms<OFT_VIDEO_MIN_INTERVAL_MS)return false;
    oft_udp_snapshot_t u;oft_udp_snapshot(&u);
    if(refresh_wait||!oft_udp_keyframe())return false;
    reassembly_reset.store(true);
    refresh_remaining=interval_ms?11:0;refresh_interval=interval_ms?interval_ms:5000;
    portENTER_CRITICAL(&mux);refresh_generation=state.last_idr_generation;portEXIT_CRITICAL(&mux);
    refresh_request_count=u.keyframe_requests;refresh_wait=esp_timer_get_time();
    missed_picture=0;recovering=false;
    return true;
}
static void stop_refresh(){refresh_remaining=0;refresh_wait=0;recovering=false;answered=0;oft_udp_cancel_keyframe();}
extern "C" void oft_video_visible(bool v){if(visible.exchange(v)!=v){left=!v;if(!v)skipped_p.store(true,std::memory_order_relaxed);wake_refresh();}}
extern "C" void oft_video_on_moving(void){if(skipped_p.load(std::memory_order_relaxed)&&visible.load(std::memory_order_relaxed))want_idr();}
extern "C" void oft_video_reset(void){if(!units)return;Unit stop{};xQueueSend(units,&stop,0);}

static TickType_t video_poll(void)
{
    int64_t now=esp_timer_get_time();oft_udp_snapshot_t u;oft_udp_snapshot(&u);
    portENTER_CRITICAL(&mux);
    int dec_res=state.decoder_result;
    uint32_t idr_gen=state.last_idr_generation;
    int64_t idr_src=state.last_idr_source_us,lost=state.lost_idr_source_us;
    portEXIT_CRITICAL(&mux);
    bool shown=visible.load();
    if(shown!=previous_visible){
        if(!shown&&gui_refresh){stop_refresh();gui_refresh=false;}
        if(shown&&!refresh_wait&&!refresh_remaining)gui_refresh=true;
        previous_visible=shown;
    }
    if((refresh_wait||refresh_remaining)&&u.state!=OFT_UDP_READY){
        stop_refresh();gui_refresh=false;
        detail("Controls not ready; picture requests stopped");
    }
    if(gui_refresh&&!refresh_wait&&!refresh_remaining&&u.state==OFT_UDP_READY){
        if(begin_refresh(OFT_VIDEO_FRESH_INTERVAL_MS))refresh_remaining=UINT32_MAX;
    }
    if(refresh_wait){
        bool received=refresh_success(u,idr_gen,idr_src,refresh_request_count,refresh_generation);
        if(recover_missing(u,idr_gen,idr_src,lost,refresh_request_count,refresh_generation,gui_refresh,missed_picture,now-refresh_wait)&&oft_udp_keyframe()){
            reassembly_reset.store(true);missed_picture++;answered=0;refresh_wait=now;
            refresh_generation=idr_gen;refresh_request_count=u.keyframe_requests;
            if(!dec_res)detail("No new IDR came; asking again");
        }else if(received){
            missed_picture=0;recovering=false;answered++;
            refresh_wait=0;refresh_due=u.keyframe_sent_us+(int64_t)(oft_udp_moving()?refresh_interval:OFT_VIDEO_REST_INTERVAL_MS)*1000;
        }else if((u.keyframe_failures&&!u.keyframe_pending&&u.keyframe_requests>refresh_request_count)||now-refresh_wait>OFT_VIDEO_MISSING_TIMEOUT_US){
            recovering=true;answered=0;
            refresh_wait=0;refresh_due=u.keyframe_failures?now+1000LL*OFT_VIDEO_RETRY_MS:now;refresh_remaining=UINT32_MAX;
            missed_picture=1;
            char why[64];snprintf(why,sizeof(why),"Picture request %s; asking again in %u s",u.keyframe_reason,OFT_VIDEO_RETRY_MS/1000);
            if(u.keyframe_failures)detail(why);
            else if(!dec_res)detail("No new IDR came; asking again");
        }
    }else if(refresh_remaining&&(now>=refresh_due||(wanted.load()&&!recovering))&&!u.action_busy){
        if(oft_udp_keyframe()){
            reassembly_reset.store(true);
            if(refresh_remaining!=UINT32_MAX)refresh_remaining--;
            refresh_generation=idr_gen;refresh_request_count=u.keyframe_requests;refresh_wait=now;
        }
    }
    if(!shown&&!refresh_wait&&!refresh_remaining&&!gui_refresh)return portMAX_DELAY;
    if(!refresh_wait&&refresh_remaining&&refresh_due>now){
        int64_t rem_ms=(refresh_due-now+999)/1000;
        if(rem_ms>100)rem_ms=100;
        return pdMS_TO_TICKS((uint32_t)rem_ms);
    }
    return pdMS_TO_TICKS(100);
}
static void refresh_worker(void *)
{
    refresh_task=xTaskGetCurrentTaskHandle();
    for(;;)ulTaskNotifyTake(pdTRUE,video_poll());
}
extern "C" void oft_video_snapshot(oft_video_snapshot_t *out)
{
    portENTER_CRITICAL(&mux);
    out->ready=state.ready;out->width=state.width;out->height=state.height;out->decode_errors=state.decode_errors;out->last_frame_us=state.last_frame_us;
    portEXIT_CRITICAL(&mux);
}
extern "C" void oft_video_feed(const uint8_t *data,size_t size,int64_t at)
{
    if(!accepting.load(std::memory_order_relaxed)||!packets||size>1472)return;
    static uint16_t feed_session;
    static bool feed_drop,feed_cont,feed_skipping,feed_shown_once;
    static uint8_t drop_group,drop_next;
    if(size>=20){
        uint16_t sess=data[2]|((uint16_t)data[3]<<8);
        if(sess!=feed_session){feed_session=sess;feed_drop=feed_cont=feed_skipping=feed_shown_once=false;skipped_p.store(false,std::memory_order_relaxed);}
        unsigned count=data[17]&127,index=2*(data[18]&31)+(data[17]>>7);
        uint8_t id=data[16];
        bool shown=visible.load(std::memory_order_relaxed);
        if(shown)feed_shown_once=true;
        bool hidden=!shown&&feed_shown_once;
        bool moving=oft_udp_moving();
        bool need_all=!hidden&&!feed_skipping&&(answered.load(std::memory_order_relaxed)<=2||moving);
        if(index==0&&size>36&&!memcmp(data+20,"\0\0\1\xff",4)){
            uint32_t mask=oft_media_nal_mask(data+36,size-36);
            bool config=(mask&0x180)!=0,idr=(mask&(1u<<5))!=0,pframe=(mask&(1u<<1))!=0&&!idr;
            if(hidden){
                if(!config){
                    feed_skipping=true;skipped_p.store(true,std::memory_order_relaxed);
                    feed_drop=true;drop_group=id;feed_cont=(count==63&&size==20+OFT_MEDIA_FRAGMENT_MAX);drop_next=(uint8_t)(id+1);
                    return;
                }
                feed_drop=feed_cont=false;
            }else if(idr){
                feed_drop=feed_cont=false;
                if(moving||answered.load(std::memory_order_relaxed)<=2){
                    feed_skipping=false;skipped_p.store(false,std::memory_order_relaxed);
                }
            }else if(pframe&&!need_all){
                feed_skipping=true;skipped_p.store(true,std::memory_order_relaxed);
                if(moving)want_idr();
                feed_drop=true;drop_group=id;feed_cont=(count==63&&size==20+OFT_MEDIA_FRAGMENT_MAX);drop_next=(uint8_t)(id+1);
                return;
            }else{
                feed_drop=feed_cont=false;
            }
        }else if(feed_drop){
            if(id==drop_group){
                if(size!=20+OFT_MEDIA_FRAGMENT_MAX)feed_cont=false;
                return;
            }
            if(feed_cont&&id==drop_next){
                drop_group=id;feed_cont=(count==63&&size==20+OFT_MEDIA_FRAGMENT_MAX);drop_next=(uint8_t)(id+1);
                return;
            }
            feed_drop=feed_cont=false;
        }
    }
    Packet p;p.at=at;p.size=(uint16_t)size;memcpy(p.bytes,data,size);
    xQueueSend(packets,&p,0);
}
extern "C" void oft_video_lock(void){if(image_lock)xSemaphoreTake(image_lock,portMAX_DELAY);}
extern "C" void oft_video_unlock(void){if(image_lock)xSemaphoreGive(image_lock);}
extern "C" uint32_t oft_video_latest(uint32_t after,const uint16_t **pixels)
{
    if(!image_generation||image_generation==after)return 0;
    *pixels=published;return image_generation;
}
static void release(Unit &u)
{
    queued_bytes.fetch_sub(u.size+64);free(u.data);
}
static void codec_trace(void *,int,const char *message)
{portENTER_CRITICAL(&mux);snprintf(state.codec_error,sizeof(state.codec_error),"%s",message?message:"");portEXIT_CRITICAL(&mux);}
static ISVCDecoder *new_decoder()
{
    ISVCDecoder *d=nullptr;if(WelsCreateDecoder(&d)||!d)return nullptr;
    int trace=WELS_LOG_ERROR;d->SetOption(DECODER_OPTION_TRACE_LEVEL,&trace);
    WelsTraceCallback cb=codec_trace;d->SetOption(DECODER_OPTION_TRACE_CALLBACK,&cb);
    int threads=0;d->SetOption(DECODER_OPTION_NUM_OF_THREADS,&threads);
    SDecodingParam p{};p.eEcActiveIdc=ERROR_CON_DISABLE;p.uiTargetDqLayer=255;
    p.sVideoProperty.size=sizeof(p.sVideoProperty);p.sVideoProperty.eVideoBsType=VIDEO_BITSTREAM_AVC;
    if(d->Initialize(&p)){WelsDestroyDecoder(d);return nullptr;}return d;
}

static inline unsigned clamp(int x){return x<0?0:x>255?255:x;}
static void convert(unsigned char **planes,const SBufferInfo &info,uint16_t *rgb)
{
    unsigned w=info.UsrData.sSystemBuffer.iWidth,h=info.UsrData.sSystemBuffer.iHeight,fit_w,fit_h;
    oft_video_fit(w,h,DW,DH,&fit_w,&fit_h);
    memset(rgb,0,RGB_BYTES);rgb+=(DH-fit_h)/2*DW+(DW-fit_w)/2;
    int ys=info.UsrData.sSystemBuffer.iStride[0],cs=info.UsrData.sSystemBuffer.iStride[1];
    uint16_t from[DW];for(unsigned x=0;x<fit_w;x++)from[x]=x*w/fit_w;
    int red[DW/2+1],green[DW/2+1],blue[DW/2+1];unsigned shown=UINT32_MAX;
    for(unsigned y=0;y<fit_h;y++,rgb+=DW){
        unsigned sy=y*h/fit_h;const uint8_t *luma=planes[0]+sy*ys,*u=planes[1]+sy/2*cs,*v=planes[2]+sy/2*cs;
        // Existing physically accepted BT.709 limited-range conversion.
        if(sy/2!=shown)for(unsigned x=0;x<=(w-1)/2&&x<=DW/2;x++){
            int U=u[x]-128,V=v[x]-128;red[x]=459*V+128-298*16;green[x]=-55*U-136*V+128-298*16;blue[x]=541*U+128-298*16;
        }
        shown=sy/2;
        for(unsigned x=0;x<fit_w;x++){
            unsigned sx=from[x],c=sx/2;int Y=298*luma[sx];
            // The panel's byte order, so that LVGL only copies.
            rgb[x]=__builtin_bswap16((uint16_t)(((clamp((Y+red[c])>>8)>>3)<<11)|((clamp((Y+green[c])>>8)>>2)<<5)|(clamp((Y+blue[c])>>8)>>3)));
        }
    }
}
static int decode_frame(ISVCDecoder *decoder,const uint8_t *data,size_t size,unsigned char **planes,SBufferInfo &info,int *frame_number=nullptr,uint64_t stamp=0)
{
    if(frame_number)*frame_number=-1;
    info.uiInBsTimeStamp=stamp;
    int result=(int)decoder->DecodeFrame2(data,(int)size,planes,&info);
    int number=-1;decoder->GetOption(DECODER_OPTION_FRAME_NUM,&number);
    if(frame_number&&number>=0)*frame_number=number;
    if(!result&&info.iBufferStatus==1&&info.uiOutYuvTimeStamp==stamp)return result;
    unsigned char *tail_planes[3]={};SBufferInfo tail{};
    tail.uiInBsTimeStamp=stamp;
    result|=(int)decoder->DecodeFrame2(nullptr,0,tail_planes,&tail);
    number=-1;decoder->GetOption(DECODER_OPTION_FRAME_NUM,&number);
    if(frame_number&&number>=0)*frame_number=number;
    if(tail.iBufferStatus&&(!info.iBufferStatus||tail.uiOutYuvTimeStamp>=info.uiOutYuvTimeStamp)){info=tail;memcpy(planes,tail_planes,sizeof(tail_planes));}
    return result;
}
static void decode_worker(void *)
{
    auto *back=(uint16_t*)heap_caps_malloc(RGB_BYTES,MALLOC_CAP_SPIRAM);
    if(!back){detail("Video unavailable: RGB allocation");vTaskDeleteWithCaps(nullptr);return;}
    ISVCDecoder *decoder=nullptr;unsigned current_epoch=0;int expected_frame_num=1;Unit u;
    unsigned shown=0,idr_ms=0,p_ms=0,convert_ms=0,late_ms=0;int64_t counted=0,rested=0;
    bool skipped=false;
    for(;;){
        if(xQueueReceive(units,&u,portMAX_DELAY)!=pdTRUE)continue;
        if(!u.data){
            oft_udp_snapshot_t s;oft_udp_snapshot(&s);
            if(decoder&&(s.state==OFT_UDP_OFF||s.state==OFT_UDP_FAULT)){
                decoder->Uninitialize();WelsDestroyDecoder(decoder);decoder=nullptr;skipped=false;
            }
            continue;
        }
        if(u.epoch!=epoch.load()){release(u);detail("Picture superseded");continue;}
        if(!u.idr&&(skipped||(answered.load()>2&&!oft_udp_moving()))){
            skipped=true;if(oft_udp_moving())want_idr();
            release(u);continue;
        }
        bool first=!decoder||current_epoch!=u.epoch;
        int64_t now=esp_timer_get_time();
        if(now-rested>1000000){vTaskDelay(1);rested=now;}
        if(!oft_video_timely(u.at,now,first)){
            give_up(u);release(u);want_idr();detail("Late picture dropped; waiting for IDR");continue;
        }
        if(now-u.at>OFT_VIDEO_BEHIND_US&&!u.idr)want_idr();
        if(!u.kept&&uxQueueMessagesWaiting(units)){release(u);continue;}
        bool ready=false;
        while(u.epoch==epoch.load()){
            oft_udp_snapshot_t s;oft_udp_snapshot(&s);
            if(s.state==OFT_UDP_READY){ready=true;break;}
            if(s.state==OFT_UDP_OFF||s.state==OFT_UDP_FAULT)break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if(!ready||u.epoch!=epoch.load()||!oft_video_timely(u.at,esp_timer_get_time(),first)){
            bool newer=u.epoch!=epoch.load();if(!newer){give_up(u);want_idr();}
            release(u);detail(newer?"Picture superseded":ready?"Late picture dropped; waiting for IDR":"Controls not ready; picture dropped");continue;
        }
        if(!decoder||current_epoch!=u.epoch){
            if(!decoder)decoder=new_decoder();
            current_epoch=u.epoch;
            if(!decoder){detail("Video decoder allocation failed");give_up(u);release(u);continue;}
        }
        portENTER_CRITICAL(&mux);state.codec_error[0]=0;portEXIT_CRITICAL(&mux);
        unsigned char *planes[3]={};SBufferInfo info{};
        int64_t begin=esp_timer_get_time();
        int frame_num=-1;int result=decode_frame(decoder,u.data,u.size,planes,info,&frame_num,(uint64_t)u.at);
        unsigned decode_ms=(unsigned)((esp_timer_get_time()-begin)/1000);
        if(!result&&info.iBufferStatus!=1)result=(int)dsFramePending;
        int w=info.UsrData.sSystemBuffer.iWidth,h=info.UsrData.sSystemBuffer.iHeight;
        bool good=!result&&planes[0]&&planes[1]&&planes[2]&&w>0&&h>0&&w<=(int)DW;
        if(!good&&!result)result=(int)dsBitstreamError;
        if(good&&info.uiOutYuvTimeStamp!=(uint64_t)u.at){
            ESP_LOGW(TAG,"timestamp mismatch");good=false;result=(int)dsBitstreamError;
        }
        if(good){
            if(!u.idr&&(frame_num<0||!oft_video_follows(frame_num,expected_frame_num))){
                ESP_LOGW(TAG,"discontinuity expected=%d observed=%d",expected_frame_num,frame_num);
                good=false;result=(int)dsBitstreamError;
            }else expected_frame_num=frame_num+u.kept;
        }
        if(good&&u.idr){wanted=false;skipped=false;idr_ms=decode_ms;}
        else if(good)p_ms=p_ms?(p_ms*7+decode_ms+4)/8:decode_ms;
        if(good&&u.epoch==epoch.load()){
            int64_t convert_start=esp_timer_get_time();convert(planes,info,back);
            convert_ms=(unsigned)((esp_timer_get_time()-convert_start)/1000);
            unsigned fit_w,fit_h;oft_video_fit(w,h,DW,DH,&fit_w,&fit_h);
            xSemaphoreTake(image_lock,portMAX_DELAY);
            portENTER_CRITICAL(&mux);state.width=fit_w;state.height=fit_h;portEXIT_CRITICAL(&mux);
            uint16_t *old=published;published=back;back=old;image_generation++;
            uint32_t gen=image_generation;xSemaphoreGive(image_lock);
            int64_t done=esp_timer_get_time();shown++;late_ms=(unsigned)((done-u.at)/1000);
            portENTER_CRITICAL(&mux);
            state.ready=true;state.last_frame_us=done;
            if(u.idr){state.last_idr_generation=gen;state.last_idr_source_us=u.at;}
            portEXIT_CRITICAL(&mux);
            wake_ui();
            if(u.idr)ESP_LOGI(TAG,"picture %lu idr=1 %dx%d bytes=%u",(unsigned long)gen,w,h,(unsigned)u.size);
            if(done-counted>=1000000){
                if(counted)ESP_LOGI(TAG,"rate fps_x10=%u idr_ms=%u p_ms=%u convert_ms=%u late_ms=%u queued=%u least_free=%u internal=%u",(unsigned)(shown*10000000LL/(done-counted)),idr_ms,p_ms,
                    convert_ms,late_ms,(unsigned)uxQueueMessagesWaiting(units),(unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
                    (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
                counted=done;shown=0;
            }
            detail("Video decoded on Mosaico");
        }else if(result){
            ESP_LOGW(TAG,"decode error=0x%x idr=%d bytes=%u free=%u largest=%u %s",result,u.idr,(unsigned)u.size,(unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),state.codec_error);
            portENTER_CRITICAL(&mux);state.decode_errors++;portEXIT_CRITICAL(&mux);
            char why[64];snprintf(why,sizeof(why),result&dsOutOfMemory?"Not enough memory for the picture (0x%x)":"Decode error 0x%x; waiting for IDR",result);
            give_up(u);want_idr();detail(why);
        }else if(good)detail("Picture superseded");
        portENTER_CRITICAL(&mux);state.decoder_result=result;portEXIT_CRITICAL(&mux);
        release(u);
    }
}
static void assembly_worker(void *)
{
    auto *g=(uint8_t*)heap_caps_malloc(OFT_MEDIA_GROUP_BYTES,MALLOC_CAP_SPIRAM);
    auto *au=(uint8_t*)heap_caps_malloc(AU_CAP,MALLOC_CAP_SPIRAM);
    auto *pkt=(Packet*)heap_caps_malloc(sizeof(Packet),MALLOC_CAP_SPIRAM);
    if(!g||!au||!pkt){detail("Video assembly allocation failed");free(g);free(au);free(pkt);vTaskDeleteWithCaps(nullptr);return;}
    oft_media_t assembler;oft_media_init(&assembler,g,au,AU_CAP);
    uint8_t config[4096];size_t config_size=0;uint32_t config_mask=0;
    bool synchronized=false;unsigned seen_epoch=epoch.load();uint16_t session=0;
    int64_t last_packet=0;detail("Waiting for SPS/PPS and IDR");accepting=true;
    for(;;){
        if(xQueueReceive(packets,pkt,portMAX_DELAY)!=pdTRUE)continue;
        if(reassembly_reset.exchange(false))for(auto &at:assembler.finished_at)if(pkt->at-at>100000)at=0;
        if(pkt->size<20||pkt->size>sizeof(pkt->bytes)){epoch.fetch_add(1);continue;}
        uint16_t next_session=pkt->bytes[2]|((uint16_t)pkt->bytes[3]<<8);
        if(next_session!=session||(last_packet&&pkt->at-last_packet>2000000)){
            if(next_session!=session){session=next_session;config_size=0;config_mask=0;}
            epoch.fetch_add(1);oft_media_init(&assembler,g,au,AU_CAP);
        }
        last_packet=pkt->at;
        if(seen_epoch!=epoch.load()){seen_epoch=epoch.load();synchronized=false;}
        unsigned lost=assembler.dropped,invalid=assembler.invalid;size_t n=oft_media_feed(&assembler,pkt->bytes,pkt->size,pkt->at);
        if(assembler.dropped!=lost){synchronized=false;lost_idr(pkt->at);want_idr();detail(assembler.declared>AU_CAP?"Picture over 256 KB dropped":"Video fragment loss; waiting for IDR");}
        else if(assembler.invalid!=invalid)detail("Video packet not understood");
        if(!n)continue;
        uint32_t mask=oft_media_nal_mask(au,n);
        unsigned ref=0,kind=9;bool vcl=oft_media_slice(au,n,&ref,&kind);
        if((mask&0x180)&&!(mask&((1u<<5)|(1u<<1)))&&n<=sizeof(config)){
            if(mask&(1u<<7)){
                if(n>config_size||memcmp(config,au,n))synchronized=false;
                config_size=0;config_mask=0;
            }
            if(config_size+n<=sizeof(config)){memcpy(config+config_size,au,n);config_size+=n;config_mask|=mask;}
        }
        bool idr=(mask&(1u<<5))!=0;
        if(left.load())synchronized=false;
        if(!oft_video_admit(idr,vcl,kind,&synchronized)){if(vcl&&!synchronized&&!left.load())want_idr();continue;}
        size_t prefix=0;
        if(idr)synchronized=false;
        if(!synchronized){
            if(((mask|config_mask)&0x180)!=0x180){lost_idr(pkt->at);detail("IDR without SPS/PPS");continue;}
            seen_epoch=epoch.fetch_add(1)+1;
            Unit obsolete;bool stop=false;while(xQueueReceive(units,&obsolete,0)==pdTRUE){if(obsolete.data)release(obsolete);else stop=true;}
            if(stop)oft_video_reset();
            prefix=config_size;
        }
        size_t bytes=prefix+n+64;uint8_t *data=nullptr;
        if(queued_bytes.load()+bytes<=QUEUED_CAP)data=(uint8_t*)heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM);
        bool ok=false;
        if(data){
            memcpy(data,config,prefix);memcpy(data+prefix,au,n);memset(data+prefix+n,0,64);
            Unit u{data,prefix+n,pkt->at,seen_epoch,idr,ref!=0};queued_bytes.fetch_add(bytes);
            ok=xQueueSend(units,&u,0)==pdTRUE;if(!ok)release(u);
        }
        if(!ok){
            synchronized=false;if(idr)lost_idr(pkt->at);want_idr();detail("Decoder overloaded; waiting for IDR");
        }else synchronized=true;
    }
}
extern "C" void oft_video_start(void)
{
    if(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)<5000000){detail("Video requires PSRAM");return;}
    packet_storage=(uint8_t*)heap_caps_malloc(PKT_SLOTS*sizeof(Packet),MALLOC_CAP_SPIRAM);
    published=(uint16_t*)heap_caps_malloc(RGB_BYTES,MALLOC_CAP_SPIRAM);
    if(!packet_storage||!published){detail("Video allocation failed");free(packet_storage);free(published);return;}
    image_lock=xSemaphoreCreateMutexStatic(&image_control);
    packets=xQueueCreateStatic(PKT_SLOTS,sizeof(Packet),packet_storage,&packet_control);
    units=xQueueCreateStatic(UNIT_SLOTS,sizeof(Unit),unit_storage,&unit_control);
    bool ok=xTaskCreatePinnedToCoreWithCaps(decode_worker,"oft_decode",24576,nullptr,1,nullptr,1,
        MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_DMA)==pdPASS;
    if(ok)ok=xTaskCreatePinnedToCoreWithCaps(assembly_worker,"oft_assemble",12288,nullptr,4,nullptr,0,
        MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_DMA)==pdPASS;
    if(ok)ok=xTaskCreate(refresh_worker,"oft_refresh",4096,nullptr,1,nullptr)==pdPASS;
    if(!ok)detail("Video worker unavailable");
}
