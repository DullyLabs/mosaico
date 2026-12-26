#include "quarter.h"
#include "decode_slice.h"
#include "memory_align.h"
#include <string.h>
namespace WelsDec {
static const int PAD=8,EDGE=32;
static int32_t taps[32][4];

static inline uint8_t clip(int32_t v){return (uint8_t)((uint32_t)v>255?(v<0?0:255):v);}

bool QuarterAlloc(PWelsDecoderContext ctx,PPicture pic,int32_t width,int32_t height)
{
    for(int i=0;i<32;i++){
        taps[i][0]=(-1024*i+64*i*i-i*i*i)/256;taps[i][2]=(1024*i+128*i*i-3*i*i*i)/256;
        taps[i][3]=(i*i*i-32*i*i)/256;taps[i][1]=256-taps[i][0]-taps[i][2]-taps[i][3];
    }
    int32_t stride[3],size[3],full[3],total=0;
    for(int p=0;p<3;p++){
        int shift=p?1:0;
        stride[p]=(width>>(2+shift))+2*PAD;size[p]=stride[p]*((height>>(2+shift))+2*PAD);
        full[p]=(width>>shift)+2*EDGE;total+=size[p]+full[p]*(17-8*shift);
    }
    uint8_t *at=(uint8_t*)ctx->pMemAlign->WelsMallocz(total,"small picture");
    pic->pBuffer[0]=at;
    if(!at)return false;
    for(int p=0;p<3;p++){pic->pStrip[p]=at+full[p]+EDGE;pic->iLinesize[p]=full[p];at+=full[p]*(p?9:17);}
    for(int p=0;p<3;p++){pic->pSmall[p]=at+PAD*stride[p]+PAD;pic->iSmallStride[p]=stride[p];at+=size[p];}
    return true;
}

void QuarterRow(PWelsDecoderContext ctx)
{
    PDqLayer layer=ctx->pCurDqLayer;PPicture pic=ctx->pDec;
    layer->pScaledTCoeff=ctx->sMb.pScaledTCoeff[0]-layer->iMbXyIndex;
    bool ready=pic->pData[0]==pic->pStrip[0]-layer->iMbY*16*pic->iLinesize[0];
    if(ready&&layer->iMbX&&layer->iMbXyIndex!=layer->sLayerInfo.sSliceInLayer.sSliceHeaderExt.sSliceHeader.iFirstMbInSlice)return;
    pic->bWhole=ctx->eSliceType==I_SLICE&&(pic->bWhole||!layer->iMbXyIndex);
    for(int p=0;p<3;p++){
        int rows=p?8:16,stride=pic->iLinesize[p];
        if(!layer->iMbX&&layer->iMbY&&pic->bWhole)memcpy(pic->pStrip[p]-stride-EDGE,pic->pStrip[p]+(rows-1)*stride-EDGE,stride);
        pic->pData[p]=pic->pStrip[p]-layer->iMbY*rows*stride;
    }
}

static void edges(PDqLayer layer,PPicture pic)
{
    for(int p=0;p<3;p++){
        int cells=p?2:4,small=pic->iSmallStride[p],stride=pic->iLinesize[p];
        const uint8_t *from=pic->pSmall[p]+(layer->iMbY*small+layer->iMbX)*cells;
        uint8_t *to=pic->pStrip[p]+layer->iMbX*cells*4;
        if(layer->iMbY)for(int i=-1;i<cells*3/2;i++)memset(to-stride+i*4,from[i-small],4);
        if(layer->iMbX)for(int i=0;i<cells*4;i++)to[i*stride-1]=from[(i>>2)*small-1];
    }
}
static void shrink(PDqLayer layer,PPicture pic)
{
    for(int p=0;p<3;p++){
        int cells=p?2:4,stride=pic->iLinesize[p];
        uint8_t *to=pic->pSmall[p]+(layer->iMbY*pic->iSmallStride[p]+layer->iMbX)*cells;
        const uint8_t *from=pic->pStrip[p]+layer->iMbX*cells*4;
        for(int y=0;y<cells;y++,to+=pic->iSmallStride[p],from+=4*stride)for(int x=0;x<cells;x++){
            uint32_t sum=0;
            for(int i=0;i<4;i++){uint32_t four=*(const uint32_t*)(from+i*stride+4*x);sum+=(four&0xff00ff)+((four>>8)&0xff00ff);}
            to[x]=(uint8_t)(((sum&0xffff)+(sum>>16)+8)>>4);
        }
    }
}

template<int N> static void move(const PPicture ref,int p,int32_t x,int32_t y,uint8_t *to,int32_t to_stride)
{
    int right=ref->iWidthInPixel>>(p?3:2),bottom=ref->iHeightInPixel>>(p?3:2),stride=ref->iSmallStride[p];
    x=WELS_CLIP3(x,(2-PAD)*32,(right+2)*32);y=WELS_CLIP3(y,(2-PAD)*32,(bottom+2)*32);
    const uint8_t *from=ref->pSmall[p]+(y>>5)*stride+(x>>5);
    int32_t mid[N+3][N];
    if(!(y&31)){
        const int32_t a=taps[x&31][0],b=taps[x&31][1],c=taps[x&31][2],d=taps[x&31][3];
        for(int j=0;j<N;j++,to+=to_stride,from+=stride)for(int i=0;i<N;i++)
            to[i]=x&31?clip((from[i-1]*a+from[i]*b+from[i+1]*c+from[i+2]*d+128)>>8):from[i];
        return;
    }
    from-=stride;
    if(x&31){
        const int32_t a=taps[x&31][0],b=taps[x&31][1],c=taps[x&31][2],d=taps[x&31][3];
        for(int j=0;j<N+3;j++,from+=stride)for(int i=0;i<N;i++)mid[j][i]=from[i-1]*a+from[i]*b+from[i+1]*c+from[i+2]*d;
    }else for(int j=0;j<N+3;j++,from+=stride)for(int i=0;i<N;i++)mid[j][i]=from[i]<<8;
    const int32_t a=taps[y&31][0],b=taps[y&31][1],c=taps[y&31][2],d=taps[y&31][3];
    for(int j=0;j<N;j++,to+=to_stride)for(int i=0;i<N;i++)
        to[i]=clip((mid[j][i]*a+mid[j+1][i]*b+mid[j+2][i]*c+mid[j+3][i]*d+32768)>>16);
}
static void weigh(uint8_t *to,int stride,int w,int h,int32_t weight,int32_t offset,uint32_t shift)
{
    for(;h--;to+=stride)for(int i=0;i<w;i++)to[i]=clip(((to[i]*weight+(shift?1<<(shift-1):0))>>shift)+offset);
}

static void means(const int16_t *c,int32_t out[4])
{
    int32_t low[8],odd[8];
    for(int v=0;v<8;v++){
        const int16_t *r=c+8*v;
        low[v]=32*r[0];odd[v]=31*r[1]-11*r[3]+7*r[5]-5*r[7];
    }
    int32_t a=32*low[0],b=31*low[1]-11*low[3]+7*low[5]-5*low[7],d=32*odd[0],e=31*odd[1]-11*odd[3]+7*odd[5]-5*odd[7];
    out[0]=(a+b+d+e+32768)>>16;out[1]=(a+b-d-e+32768)>>16;out[2]=(a-b+d-e+32768)>>16;out[3]=(a-b-d+e+32768)>>16;
}

int32_t QuarterBlock(PWelsDecoderContext ctx)
{
    PDqLayer layer=ctx->pCurDqLayer;PPicture pic=ctx->pDec;int32_t xy=layer->iMbXyIndex;uint32_t type=pic->pMbType[xy];
    if(IS_INTRA(type)){
        if(type!=MB_TYPE_INTRA_PCM){
            if(!pic->bWhole)edges(layer,pic);
            WelsMbIntraPredictionConstruction(ctx,layer,1);
        }
        shrink(layer,pic);
        return ERR_NONE;
    }
    if(!IS_INTER(type)||ctx->eSliceType!=P_SLICE)return ERR_INFO_MB_RECON_FAIL;
    int32_t stride=pic->iSmallStride[0],strideC=pic->iSmallStride[1],x=layer->iMbX*4,y=layer->iMbY*4;
    uint8_t *luma=pic->pSmall[0]+y*stride+x,*chroma[2]={pic->pSmall[1]+y/2*strideC+x/2,pic->pSmall[2]+y/2*strideC+x/2};
    const int16_t (*mv)[2]=pic->pMv[LIST_0][xy];const int8_t *refs=pic->pRefIndex[LIST_0][xy];
    bool whole=type&(MB_TYPE_16x16|MB_TYPE_SKIP);
    for(int b=0;b<(whole?1:4);b++){
        int bx=(b&1)*2,by=(b>>1)*2,at=by*4+bx,cells=whole?4:2,ref=refs[at];
        PPicture from=ref>=0?ctx->sRefPic.pRefList[LIST_0][ref]:NULL;
        if(!from||!from->pBuffer[0]||from->iWidthInPixel!=pic->iWidthInPixel||from->iHeightInPixel!=pic->iHeightInPixel)return ERR_INFO_MB_RECON_FAIL;
        uint8_t *to=luma+by*stride+bx;
        uint32_t v0,v1,v2,v3;memcpy(&v0,mv[at],4);memcpy(&v1,mv[at+1],4);memcpy(&v2,mv[at+4],4);memcpy(&v3,mv[at+5],4);
        if(whole)move<4>(from,0,x*32+mv[0][0]*2,y*32+mv[0][1]*2,to,stride);
        else if(v0==v1&&v0==v2&&v0==v3)move<2>(from,0,(x+bx)*32+mv[at][0]*2,(y+by)*32+mv[at][1]*2,to,stride);
        else for(int i=0;i<4;i++){
            int dx=i&1,dy=i>>1;const int16_t *v=mv[at+dy*4+dx];
            move<1>(from,0,(x+bx+dx)*32+v[0]*2,(y+by+dy)*32+v[1]*2,to+dy*stride+dx,stride);
        }
        for(int p=0;p<2;p++){
            uint8_t *c=chroma[p]+by/2*strideC+bx/2;int32_t cx=(x+bx)*16+mv[at][0],cy=(y+by)*16+mv[at][1];
            if(whole)move<2>(from,p+1,cx,cy,c,strideC);else move<1>(from,p+1,cx,cy,c,strideC);
        }
        if(layer->bUseWeightPredictionFlag){
            const SPredWeightTabSyn *t=layer->pPredWeightTable;
            weigh(to,stride,cells,cells,t->sPredList[LIST_0].iLumaWeight[ref],t->sPredList[LIST_0].iLumaOffset[ref],t->uiLumaLog2WeightDenom);
            for(int p=0;p<2;p++)weigh(chroma[p]+by/2*strideC+bx/2,strideC,cells/2,cells/2,t->sPredList[LIST_0].iChromaWeight[ref][p],
                t->sPredList[LIST_0].iChromaOffset[ref][p],t->uiChromaLog2WeightDenom);
        }
    }
    int32_t cbp=layer->pCbp[xy];const int16_t *c=layer->pScaledTCoeff[xy];
    for(int b=0;b<4;b++,c+=64)if(cbp&(1<<b)){
        int32_t add[4];uint8_t *to=luma+(b>>1)*2*stride+(b&1)*2;
        if(layer->pTransformSize8x8Flag[xy])means(c,add);
        else for(int i=0;i<4;i++)add[i]=(c[16*i]+32)>>6;
        for(int i=0;i<4;i++)if(add[i]){uint8_t *q=to+(i>>1)*stride+(i&1);*q=clip(*q+add[i]);}
    }
    if(cbp>>4)for(int p=0;p<2;p++,c+=64)for(int i=0;i<4;i++){uint8_t *q=chroma[p]+(i>>1)*strideC+(i&1);*q=clip(*q+((c[16*i]+32)>>6));}
    return ERR_NONE;
}

void QuarterExpand(PPicture pic)
{
    for(int p=0;p<3;p++){
        int w=pic->iWidthInPixel>>(p?3:2),h=pic->iHeightInPixel>>(p?3:2),stride=pic->iSmallStride[p];
        uint8_t *row=pic->pSmall[p];
        for(int y=0;y<h;y++,row+=stride){memset(row-PAD,row[0],PAD);memset(row+w,row[w-1],PAD);}
        for(int y=1;y<=PAD;y++){memcpy(pic->pSmall[p]-PAD-y*stride,pic->pSmall[p]-PAD,stride);memcpy(row-PAD+(y-1)*stride,row-PAD-stride,stride);}
    }
}
}
