#include "oft_video.h"
#include "oft_video_policy.h"
extern "C" {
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
static constexpr size_t AU_CAP=262144,QUEUED_CAP=256*1024;
static constexpr unsigned DW=OFT_VIDEO_WIDTH,DH=OFT_VIDEO_HEIGHT,RGB_BYTES=DW*DH*2;
struct Packet {int64_t at;uint32_t hash;uint16_t size;uint8_t bytes[1472];};
struct Unit {uint8_t *data;size_t size;int64_t at;unsigned epoch;bool idr;};
static QueueHandle_t packets,units;
static StaticQueue_t packet_control,unit_control;
static StaticSemaphore_t image_control;
static SemaphoreHandle_t image_lock;
static uint8_t *packet_storage;
static uint8_t unit_storage[128*sizeof(Unit)];
static std::atomic<bool> accepting{false};
static std::atomic<unsigned> epoch{1},queued_bytes{0};
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static oft_video_snapshot_t view;
static uint16_t *published;
static uint32_t image_generation;
static const char *TAG="oft_video";
static void detail(const char *s);
static std::atomic<bool> reassembly_reset{false};
static unsigned refresh_remaining,refresh_interval=5000;
static int64_t refresh_due,refresh_wait;
static uint32_t refresh_generation,refresh_request_count;
static std::atomic<TaskHandle_t> refresh_task{nullptr};
static void wake_refresh()
{TaskHandle_t task=refresh_task.load();if(task)xTaskNotifyGive(task);}
static std::atomic<bool> visible{false};
static bool gui_refresh,previous_visible;
/* At most one predicted picture after each IDR, none once a reference was lost. */
static std::atomic<bool> burst_disabled{false};
static unsigned burst_budget(){return burst_disabled.load()?0:1;}
static unsigned missed_picture;
static unsigned recovery_level;
static bool refresh_success(const oft_udp_snapshot_t &u,const oft_video_snapshot_t &s,unsigned requests,uint32_t generation)
{return u.state==OFT_UDP_READY&&u.keyframe_requests>requests&&
    u.keyframe_replies==u.keyframe_requests&&s.last_idr_generation!=generation&&s.last_idr_source_us>u.keyframe_sent_us;}
static bool recover_missing(const oft_udp_snapshot_t &u,const oft_video_snapshot_t &s,
    unsigned requests,uint32_t generation,bool gui,unsigned missed,int64_t age)
{
    bool known_loss=s.lost_idr_source_us>u.keyframe_sent_us&&age>=(int64_t)OFT_VIDEO_MIN_INTERVAL_MS*1000;
    return gui&&!missed&&(age>OFT_VIDEO_MISSING_TIMEOUT_US||known_loss)&&!s.busy&&u.state==OFT_UDP_READY&&
        u.keyframe_requests>requests&&u.keyframe_replies==u.keyframe_requests&&
        !refresh_success(u,s,requests,generation);
}
static bool begin_refresh(unsigned interval_ms)
{
    if(interval_ms&&interval_ms<OFT_VIDEO_MIN_INTERVAL_MS)return false;
    oft_udp_snapshot_t u;oft_udp_snapshot(&u);oft_video_snapshot_t s;oft_video_snapshot(&s);
    if(refresh_wait||!oft_udp_keyframe())return false;
    reassembly_reset.store(true);
    refresh_remaining=interval_ms?11:0;refresh_interval=interval_ms?interval_ms:5000;
    refresh_generation=s.last_idr_generation;refresh_request_count=u.keyframe_requests;
    refresh_wait=esp_timer_get_time();
    missed_picture=0;recovery_level=0;
    portENTER_CRITICAL(&mux);view.sparse_live=interval_ms!=0;view.refresh_interval_ms=refresh_interval;view.refresh_failures=0;view.refresh_recovering=false;view.retry_after_ms=0;portEXIT_CRITICAL(&mux);
    return true;
}
static void stop_refresh()
{refresh_remaining=0;refresh_wait=0;recovery_level=0;oft_udp_cancel_keyframe();portENTER_CRITICAL(&mux);view.sparse_live=false;view.refresh_recovering=false;view.retry_after_ms=0;portEXIT_CRITICAL(&mux);}
extern "C" void oft_video_visible(bool v){visible.store(v);}
static void video_poll(void)
{
    int64_t now=esp_timer_get_time();oft_udp_snapshot_t u;oft_udp_snapshot(&u);
    oft_video_snapshot_t s;oft_video_snapshot(&s);
    bool shown=visible.load();
    if(shown!=previous_visible){
        if(!shown&&gui_refresh){stop_refresh();gui_refresh=false;}
        if(shown&&!refresh_wait&&!refresh_remaining)gui_refresh=true;
        previous_visible=shown;
    }
    if((refresh_wait||refresh_remaining)&&u.state!=OFT_UDP_READY){
        stop_refresh();gui_refresh=false;
        portENTER_CRITICAL(&mux);view.refresh_failures++;portEXIT_CRITICAL(&mux);
        detail("Controls not ready; picture requests stopped");
    }
    if(gui_refresh&&!refresh_wait&&!refresh_remaining&&u.state==OFT_UDP_READY&&!s.busy){
        if(begin_refresh(OFT_VIDEO_FRESH_INTERVAL_MS))refresh_remaining=UINT32_MAX; // Explicit visible-page lifetime.
    }
    if(refresh_wait){
        bool received=refresh_success(u,s,refresh_request_count,refresh_generation);
        if(recover_missing(u,s,refresh_request_count,refresh_generation,gui_refresh,missed_picture,now-refresh_wait)&&oft_udp_keyframe()){
            reassembly_reset.store(true);missed_picture=1;refresh_wait=now;
            refresh_generation=s.last_idr_generation;refresh_request_count=u.keyframe_requests;
            portENTER_CRITICAL(&mux);view.refresh_recoveries++;portEXIT_CRITICAL(&mux);
            if(!s.decoder_result)detail("No new IDR came; asking again");
        }else if(received){
            missed_picture=0;recovery_level=0;
            refresh_wait=0;refresh_due=u.keyframe_sent_us+(int64_t)refresh_interval*1000;
            portENTER_CRITICAL(&mux);view.refresh_completed++;view.refresh_recovering=false;view.retry_after_ms=0;portEXIT_CRITICAL(&mux);
        }else if((u.keyframe_failures&&!u.keyframe_pending&&u.keyframe_requests>refresh_request_count)||now-refresh_wait>OFT_VIDEO_MISSING_TIMEOUT_US){
            unsigned delay=oft_video_backoff_ms(u.keyframe_failures?u.keyframe_failures-1:recovery_level);if(recovery_level<3)recovery_level++;
            refresh_wait=0;refresh_due=now+(int64_t)delay*1000;refresh_remaining=UINT32_MAX;
            missed_picture=1; // No new fast-retry loop until a real image arrives.
            portENTER_CRITICAL(&mux);view.refresh_recovering=true;view.retry_after_ms=delay;view.refresh_recoveries++;portEXIT_CRITICAL(&mux);
            char why[64];snprintf(why,sizeof(why),"Picture request %s; asking again in %u s",u.keyframe_reason,delay/1000);
            if(u.keyframe_failures)detail(why);
            else if(!s.decoder_result)detail("No new IDR came; asking again");
        }
    }else if(refresh_remaining&&now>=refresh_due&&!u.action_busy&&!s.busy&&!s.queued_units){
        if(oft_udp_keyframe()){
            reassembly_reset.store(true);
            if(refresh_remaining!=UINT32_MAX)refresh_remaining--;
            refresh_generation=s.last_idr_generation;refresh_request_count=u.keyframe_requests;refresh_wait=now;
        }
    }
    if(!refresh_remaining&&!refresh_wait){portENTER_CRITICAL(&mux);view.sparse_live=false;portEXIT_CRITICAL(&mux);}
    portENTER_CRITICAL(&mux);
    view.retry_after_ms=view.refresh_recovering&&!refresh_wait&&refresh_due>now?(unsigned)((refresh_due-now+999)/1000):0;
    portEXIT_CRITICAL(&mux);
}
static void refresh_worker(void *)
{
    refresh_task=xTaskGetCurrentTaskHandle();
    for(;;){
        video_poll();
        /* Decode completion wakes this owner, not the UDP writer directly.
           The100ms fallback still handles cadence deadlines, ACKs and loss.
           Notifications coalesce; an early wake never bypasses due/busy gates. */
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(100));
    }
}
static uint32_t checksum(const uint8_t *p,size_t n){uint32_t h=2166136261u;for(size_t i=0;i<n;i++)h=(h^p[i])*16777619u;return h;}
static void detail(const char *s)
{
    portENTER_CRITICAL(&mux);bool changed=strcmp(view.detail,s);snprintf(view.detail,sizeof(view.detail),"%s",s);portEXIT_CRITICAL(&mux);
    if(changed)ESP_LOGI(TAG,"%s",s);
}
extern "C" void oft_video_snapshot(oft_video_snapshot_t *out)
{
    portENTER_CRITICAL(&mux);*out=view;portEXIT_CRITICAL(&mux);
    out->queued_bytes=queued_bytes.load();out->queued_units=units?uxQueueMessagesWaiting(units):0;
    if(out->last_source_us)out->source_age_ms=(esp_timer_get_time()-out->last_source_us)/1000;
    if(!out->last_frame_us||esp_timer_get_time()-out->last_frame_us>3000000)out->fps_milli=0;
}
extern "C" void oft_video_feed(const uint8_t *data,size_t size,int64_t at)
{
    if(!accepting.load()||!packets||size>1472)return;
    Packet p;p.at=at;p.size=(uint16_t)size;memcpy(p.bytes,data,size);p.hash=checksum(p.bytes,size);
    bool ok=xQueueSend(packets,&p,0)==pdTRUE;
    portENTER_CRITICAL(&mux);view.packets++;if(!ok)view.queue_drops++;portEXIT_CRITICAL(&mux);
}
extern "C" uint32_t oft_video_copy(uint16_t *dst,size_t capacity,uint32_t after)
{
    if(!image_lock||!dst||capacity<RGB_BYTES)return 0;
    xSemaphoreTake(image_lock,portMAX_DELAY);uint32_t result=0;
    if(image_generation&&image_generation!=after){memcpy(dst,published,RGB_BYTES);result=image_generation;}
    xSemaphoreGive(image_lock);return result;
}
static void release(Unit &u)
{
    queued_bytes.fetch_sub(u.size+64);free(u.data);
    if(units&&uxQueueMessagesWaiting(units)==0)wake_refresh();
}
static void codec_trace(void *,int,const char *message)
{portENTER_CRITICAL(&mux);snprintf(view.codec_error,sizeof(view.codec_error),"%s",message?message:"");portEXIT_CRITICAL(&mux);}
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
static uint8_t clamp(int x){return(uint8_t)(x<0?0:x>255?255:x);}
static void convert(unsigned char **planes,const SBufferInfo &info,uint16_t *rgb)
{
    unsigned w=info.UsrData.sSystemBuffer.iWidth,h=info.UsrData.sSystemBuffer.iHeight,fit_w,fit_h;
    oft_video_fit(w,h,DW,DH,&fit_w,&fit_h);
    memset(rgb,0,RGB_BYTES);rgb+=(DH-fit_h)/2*DW+(DW-fit_w)/2;
    int ys=info.UsrData.sSystemBuffer.iStride[0],cs=info.UsrData.sSystemBuffer.iStride[1];
    for(unsigned y=0;y<fit_h;y++){
        unsigned sy=y*h/fit_h;
        for(unsigned x=0;x<fit_w;x++){
            unsigned sx=x*w/fit_w;int Y=planes[0][sy*ys+sx]-16,U=planes[1][(sy/2)*cs+sx/2]-128,V=planes[2][(sy/2)*cs+sx/2]-128;
            // Existing physically accepted BT.709 limited-range conversion.
            uint8_t r=clamp((298*Y+459*V+128)>>8),g=clamp((298*Y-55*U-136*V+128)>>8),b=clamp((298*Y+541*U+128)>>8);
            // The panel's byte order, so that LVGL only copies.
            rgb[y*DW+x]=__builtin_bswap16((uint16_t)(((r>>3)<<11)|((g>>2)<<5)|(b>>3)));
        }
    }
}
static int decode_frame(ISVCDecoder *decoder,const uint8_t *data,size_t size,unsigned char **planes,SBufferInfo &info,int *frame_number=nullptr,uint64_t stamp=0,bool *direct=nullptr)
{
    if(frame_number)*frame_number=-1;
    if(direct)*direct=false;
    info.uiInBsTimeStamp=stamp;
    int result=(int)decoder->DecodeFrame2(data,(int)size,planes,&info);
    int number=-1;decoder->GetOption(DECODER_OPTION_FRAME_NUM,&number);
    if(frame_number&&number>=0)*frame_number=number;
    if(!result&&info.iBufferStatus==1&&info.uiOutYuvTimeStamp==stamp){if(direct)*direct=true;return result;}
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
    int64_t fps_start=esp_timer_get_time();unsigned fps_count=0;
    for(;;){
        if(xQueueReceive(units,&u,pdMS_TO_TICKS(100))!=pdTRUE){
            oft_udp_snapshot_t s;oft_udp_snapshot(&s);
            if(decoder&&(s.state==OFT_UDP_OFF||s.state==OFT_UDP_FAULT)){
                decoder->Uninitialize();WelsDestroyDecoder(decoder);decoder=nullptr;
            }
            continue;
        }
        if(u.epoch!=epoch.load()){release(u);detail("Picture superseded");continue;}
        bool first=!decoder||current_epoch!=u.epoch;
        unsigned predicted_ms;portENTER_CRITICAL(&mux);predicted_ms=view.p_decode_ms+view.convert_ms;portEXIT_CRITICAL(&mux);
        bool predicted_late=!u.idr&&!oft_video_prediction_timely(u.at,esp_timer_get_time(),predicted_ms,OFT_VIDEO_FRESH_BUDGET_MS);
        if(!oft_video_timely(u.at,esp_timer_get_time(),first)||predicted_late){
            portENTER_CRITICAL(&mux);view.deadline_drops++;portEXIT_CRITICAL(&mux);
            epoch.fetch_add(1);release(u);detail("Late picture dropped; waiting for IDR");continue;
        }
        bool ready=false;
        while(u.epoch==epoch.load()){
            oft_udp_snapshot_t s;oft_udp_snapshot(&s);
            if(s.state==OFT_UDP_READY){ready=true;break;}
            if(s.state==OFT_UDP_OFF||s.state==OFT_UDP_FAULT)break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if(!ready||u.epoch!=epoch.load()||!oft_video_timely(u.at,esp_timer_get_time(),first)){
            release(u);detail(u.epoch!=epoch.load()?"Picture superseded":ready?"Late picture dropped; waiting for IDR":"Controls not ready; picture dropped");continue;
        }
        if(!decoder||current_epoch!=u.epoch){
            // A verified complete IDR resets references itself. Reuse allocated
            // picture storage instead of zeroing ~10MB on every sparse refresh.
            if(!decoder)decoder=new_decoder();
            current_epoch=u.epoch;
            if(!decoder){detail("Video decoder allocation failed");epoch.fetch_add(1);release(u);continue;}
        }
        portENTER_CRITICAL(&mux);view.busy=true;view.attempts++;view.decode_input_bytes=u.size;view.codec_error[0]=0;
        view.queue_age_ms=(esp_timer_get_time()-u.at)/1000;portEXIT_CRITICAL(&mux);
        unsigned char *planes[3]={};SBufferInfo info{};
        int64_t begin=esp_timer_get_time();
        // Some AUs already produce output on the data call. NoDelay's unconditional
        // null call can overwrite that SBufferInfo; preserve both call results.
        int frame_num=-1;bool direct=false;int result=decode_frame(decoder,u.data,u.size,planes,info,&frame_num,(uint64_t)u.at,&direct);
        unsigned decode_ms=(esp_timer_get_time()-begin)/1000;
        if(!result&&info.iBufferStatus!=1)result=(int)dsFramePending; // Complete AU + drain must yield its picture.
        // No per-picture flush/reset: keep the real inter-frame reference chain.
        int w=info.UsrData.sSystemBuffer.iWidth,h=info.UsrData.sSystemBuffer.iHeight;
        bool good=!result&&planes[0]&&planes[1]&&planes[2]&&w>0&&h>0;
        if(!good&&!result)result=(int)dsBitstreamError;
        if(good&&info.uiOutYuvTimeStamp!=(uint64_t)u.at){
            portENTER_CRITICAL(&mux);view.timestamp_mismatches++;portEXIT_CRITICAL(&mux);
            ESP_LOGW(TAG,"timestamp expected=%lld output=%llu",(long long)u.at,info.uiOutYuvTimeStamp);
            good=false;result=(int)dsBitstreamError;
        }
        if(good){
            if(u.idr)expected_frame_num=frame_num+1;
            else if(frame_num<0||frame_num!=expected_frame_num){
                ESP_LOGW(TAG,"discontinuity expected=%d observed=%d",expected_frame_num,frame_num);
                good=false;result=(int)dsBitstreamError;
            }else ++expected_frame_num;
        }
        unsigned convert_ms=0;
        if(good&&u.epoch==epoch.load()){
            int64_t convert_start=esp_timer_get_time();convert(planes,info,back);
            convert_ms=(esp_timer_get_time()-convert_start)/1000;
            xSemaphoreTake(image_lock,portMAX_DELAY);
            uint16_t *old=published;published=back;back=old;image_generation++;
            uint32_t gen=image_generation;xSemaphoreGive(image_lock);
            portENTER_CRITICAL(&mux);view.ready=true;view.width=w;view.height=h;
            view.generation=gen;
            view.decoded_frames++;view.last_frame_us=esp_timer_get_time();view.last_source_us=u.at;
            if(direct)view.direct_outputs++;else view.drained_outputs++;
            view.output_age_ms=(unsigned)((view.last_frame_us-u.at)/1000);
            if(u.idr){view.last_idr_generation=gen;view.last_idr_source_us=u.at;view.last_idr_frame_us=view.last_frame_us;view.last_idr_decode_ms=decode_ms;}
            else{view.decoded_predicted_frames++;view.p_decode_ms=view.p_decode_ms?(view.p_decode_ms*3+decode_ms)/4:decode_ms;}
            portEXIT_CRITICAL(&mux);
            ESP_LOGI(TAG,"picture %lu idr=%d %dx%d decode_ms=%u convert_ms=%u age_ms=%u least_free=%u",(unsigned long)gen,u.idr,w,h,decode_ms,convert_ms,(unsigned)((esp_timer_get_time()-u.at)/1000),(unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
            fps_count++;detail("Video decoded on Mosaico");
        }else if(result){
            burst_disabled=true; // Dependency failure returns to IDR-only, never corrupt sampling.
            ESP_LOGW(TAG,"decode error=0x%x idr=%d bytes=%u free=%u largest=%u %s",result,u.idr,(unsigned)u.size,(unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),view.codec_error);
            portENTER_CRITICAL(&mux);view.decode_errors++;portEXIT_CRITICAL(&mux);
            char why[64];snprintf(why,sizeof(why),result&dsOutOfMemory?"Not enough memory for the picture (0x%x)":"Decode error 0x%x; waiting for IDR",result);
            epoch.fetch_add(1);detail(why);
        }else detail("Picture superseded");
        int64_t now=esp_timer_get_time();unsigned stack_free=uxTaskGetStackHighWaterMark(nullptr);
        portENTER_CRITICAL(&mux);view.busy=false;view.decoder_result=result;view.decode_ms=decode_ms;view.convert_ms=convert_ms;
        view.stack_free=stack_free;
        if(now-fps_start>=5000000){view.fps_milli=(uint64_t)fps_count*1000000000/(now-fps_start);fps_start=now;fps_count=0;}
        portEXIT_CRITICAL(&mux);release(u);vTaskDelay(1);
    }
}
static void assembly_worker(void *)
{
    auto *g=(uint8_t*)heap_caps_malloc(OFT_MEDIA_GROUP_BYTES,MALLOC_CAP_SPIRAM);
    auto *au=(uint8_t*)heap_caps_malloc(AU_CAP,MALLOC_CAP_SPIRAM);
    if(!g||!au){detail("Video assembly allocation failed");free(g);free(au);vTaskDeleteWithCaps(nullptr);return;}
    oft_media_t assembler;oft_media_init(&assembler,g,au,AU_CAP);
    uint8_t config[4096];size_t config_size=0;uint32_t config_mask=0;
    bool synchronized=false;unsigned seen_epoch=epoch.load(),remaining_predicted=0;uint16_t session=0;
    int64_t last_packet=0;Packet p;detail("Waiting for SPS/PPS and IDR");accepting=true;
    for(;;){
        if(xQueueReceive(packets,&p,pdMS_TO_TICKS(100))!=pdTRUE)continue;
        if(reassembly_reset.exchange(false)){
            remaining_predicted=0;
            // The camera can restart group numbering on an IDR request. Do not
            // mistake the new independent picture for a recently ACKed old one.
            assembler.group_active=assembler.continuation=assembler.protect_idr=false;assembler.used=0;assembler.received=0;
            memset(assembler.finished_at,0,sizeof(assembler.finished_at));
        }
        if(p.size<20||p.size>sizeof(p.bytes)||checksum(p.bytes,p.size)!=p.hash){
            portENTER_CRITICAL(&mux);view.copy_errors++;portEXIT_CRITICAL(&mux);epoch.fetch_add(1);detail("Video packet corrupted; waiting for IDR");continue;
        }
        uint16_t next_session=p.bytes[2]|((uint16_t)p.bytes[3]<<8);
        if(next_session!=session||(last_packet&&p.at-last_packet>2000000)){
            session=next_session;config_size=0;config_mask=0;epoch.fetch_add(1);oft_media_init(&assembler,g,au,AU_CAP);
        }
        last_packet=p.at;
        if(seen_epoch!=epoch.load()){seen_epoch=epoch.load();synchronized=false;}
        unsigned lost=assembler.dropped,invalid=assembler.invalid;size_t n=oft_media_feed(&assembler,p.bytes,p.size,p.at);
        if(assembler.dropped!=lost){synchronized=false;detail(assembler.declared>AU_CAP?"Picture over 256 KB dropped":"Video fragment loss; waiting for IDR");}
        else if(assembler.invalid!=invalid)detail("Video packet not understood");
        portENTER_CRITICAL(&mux);view.units=assembler.complete;view.assembly_drops=assembler.dropped;
        view.invalid=assembler.invalid+assembler.conflicts;view.lost_idr_source_us=assembler.lost_idr_source_us;view.lost_idrs=assembler.lost_idrs;portEXIT_CRITICAL(&mux);
        if(!n)continue;
        uint32_t mask=oft_media_nal_mask(au,n);
        unsigned ref=0,kind=9;bool vcl=oft_media_slice(au,n,&ref,&kind);
        if((mask&0x180)&&!(mask&((1u<<5)|(1u<<1)))&&n<=sizeof(config)){
            if(mask&(1u<<7)){config_size=0;config_mask=0;}
            if(config_size+n<=sizeof(config)){memcpy(config+config_size,au,n);config_size+=n;config_mask|=mask;}
        }
        portENTER_CRITICAL(&mux);view.nal_mask=mask;view.au_bytes=n;portEXIT_CRITICAL(&mux);
        bool idr=(mask&(1u<<5))!=0;
        if(!oft_video_admit(idr,vcl,kind,burst_budget(),&synchronized,&remaining_predicted))continue;
        size_t prefix=0;
        if(mask&(1u<<5)){
            // A genuine new random-access point supersedes old queued pictures.
            // This also prevents startup/leftover GOPs hiding enable's fresh IDR.
            synchronized=false;
        }
        if(!synchronized){
            if(((mask|config_mask)&0x180)!=0x180){detail("IDR without SPS/PPS");continue;}
            seen_epoch=epoch.fetch_add(1)+1;
            Unit obsolete;while(xQueueReceive(units,&obsolete,0)==pdTRUE)release(obsolete);
            prefix=config_size;
        }
        // Bound bytes and count. Never skip arbitrary P references or grow delay forever.
        size_t bytes=prefix+n+64;uint8_t *data=nullptr;
        if(queued_bytes.load()+bytes<=QUEUED_CAP)data=(uint8_t*)heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM);
        bool ok=false;
        if(data){
            memcpy(data,config,prefix);memcpy(data+prefix,au,n);memset(data+prefix+n,0,64);
            Unit u{data,prefix+n,p.at,seen_epoch,idr};queued_bytes.fetch_add(bytes);
            ok=xQueueSend(units,&u,0)==pdTRUE;if(!ok)release(u);
        }
        if(!ok){
            portENTER_CRITICAL(&mux);view.au_queue_drops++;portEXIT_CRITICAL(&mux);
            synchronized=false;detail("Decoder overloaded; waiting for IDR");
        }else{
            synchronized=true;
            if(idr){
                portENTER_CRITICAL(&mux);
                remaining_predicted=oft_video_predicted_prefix(burst_budget(),view.last_idr_decode_ms,view.p_decode_ms,view.convert_ms,OFT_VIDEO_FRESH_BUDGET_MS);
                portEXIT_CRITICAL(&mux);
            }
        }
    }
}
extern "C" void oft_video_start(void)
{
    if(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)<5000000){detail("Video requires PSRAM");return;}
    packet_storage=(uint8_t*)heap_caps_malloc(128*sizeof(Packet),MALLOC_CAP_SPIRAM);
    published=(uint16_t*)heap_caps_malloc(RGB_BYTES,MALLOC_CAP_SPIRAM);
    if(!packet_storage||!published){detail("Video allocation failed");free(packet_storage);free(published);return;}
    image_lock=xSemaphoreCreateMutexStatic(&image_control);
    packets=xQueueCreateStatic(128,sizeof(Packet),packet_storage,&packet_control);
    units=xQueueCreateStatic(128,sizeof(Unit),unit_storage,&unit_control);
    // DMA capability excludes LP/RTC RAM on ESP32-S31.
    bool ok=xTaskCreatePinnedToCoreWithCaps(decode_worker,"oft_decode",24576,nullptr,1,nullptr,1,
        MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_DMA)==pdPASS;
    // Drain bursts before low-priority decode; keep the control writer above us.
    if(ok)ok=xTaskCreatePinnedToCoreWithCaps(assembly_worker,"oft_assemble",12288,nullptr,4,nullptr,1,
        MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_DMA)==pdPASS;
    if(ok)ok=xTaskCreate(refresh_worker,"oft_refresh",4096,nullptr,1,nullptr)==pdPASS;
    portENTER_CRITICAL(&mux);view.available=ok;portEXIT_CRITICAL(&mux);
    if(!ok)detail("Video worker unavailable");
}
