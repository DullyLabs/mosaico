#pragma once
#include "cabac_decoder.h"
namespace WelsDec {
struct Bins {
    PWelsCabacDecEngine engine;uint32_t range,offset;int32_t bits;const uint8_t *at,*end;
    explicit Bins(PWelsCabacDecEngine e):engine(e),range(e->uiRange),offset(e->uiOffset),bits(e->iBitsLeft),at(e->pBuffCurr),end(e->pBuffEnd){}
    int32_t done()
    {
        engine->uiRange=range;engine->uiOffset=offset;engine->iBitsLeft=bits;engine->pBuffCurr=(uint8_t*)at;
        return at>end+4?GENERATE_ERROR_NO(ERR_LEVEL_MB_DATA,ERR_CABAC_NO_BS_TO_READ):ERR_NONE;
    }
    inline void refill()
    {
        offset=offset<<16|(at<end?at[0]<<8:0)|(at+1<end?at[1]:0);at+=2;bits+=16;
    }
    inline __attribute__((always_inline)) unsigned bin(PWelsCabacCtx c)
    {
        unsigned state=c->uiState,value=c->uiMPS;
        uint32_t lps=g_kuiCabacRangeLps[state][(range>>6)&3],rest=range-lps,cut=rest<<bits;
        if(offset<cut){
            c->uiState=g_kuiStateTransTable[state][1];range=rest;
            if(rest>=WELS_CABAC_QUARTER)return value;
            range<<=1;bits--;
        }else{
            int shift=g_kRenormTable256[lps];
            offset-=cut;range=lps<<shift;bits-=shift;
            if(!state)c->uiMPS=value^1;
            c->uiState=g_kuiStateTransTable[state][0];value^=1;
        }
        if(bits<=0)refill();
        return value;
    }
    inline unsigned bypass()
    {
        uint32_t cut=range<<--bits;unsigned value=offset>=cut;
        if(value)offset-=cut;
        if(bits<=0)refill();
        return value;
    }
    inline unsigned terminate()
    {
        range-=2;
        if(offset>=range<<bits)return 1;
        if(range<WELS_CABAC_QUARTER){range<<=1;if(--bits<=0)refill();}
        return 0;
    }
};
}
