template<bool EIGHT> static inline __attribute__((always_inline)) unsigned Positions(Bins &b,PWelsCabacCtx map,PWelsCabacCtx last,int end,uint8_t *at)
{
    unsigned n=0;
    for(int i=0;i<end;i++)if(b.bin(map+(EIGHT?g_kuiIdx2CtxSignificantCoeffFlag8x8[i]:i))){
        at[n++]=i;
        if(b.bin(last+(EIGHT?g_kuiIdx2CtxLastSignificantCoeffFlag8x8[i]:i)))return n;
    }
    at[n++]=end;return n;
}
struct Levels {
    PWelsCabacCtx one,abs;int most,c1,c2;
    inline __attribute__((always_inline)) int32_t next(Bins &b)
    {
        int32_t v=1;
        if(b.bin(one+c1)){
            for(v=2;v<15&&b.bin(abs+c2);)v++;
            if(v==15){int k=0;while(k<16&&b.bypass())v+=1<<k++;while(k--)v+=b.bypass()<<k;}
            if(c2<most)c2++;
            c1=0;
        }else if(c1&&c1<4)c1++;
        return b.bypass()?-v:v;
    }
};

static inline __attribute__((always_inline)) unsigned Coded(Bins &b,PWelsNeighAvail near,const uint8_t *nzc,int index,int kind,PWelsDecoderContext ctx)
{
    PDqLayer layer=ctx->pCurDqLayer;const uint32_t *type=layer->pDec->pMbType+layer->iMbXyIndex;int up=-layer->iMbWidth;
    unsigned left=!!IS_INTRA(type[0]),top=left;PWelsCabacCtx c=ctx->pCabacCtx+NEW_CTX_OFFSET_CBF+g_kBlockCat2CtxOffsetCBF[kind];
    if(kind==I16_LUMA_DC||kind==CHROMA_DC_U||kind==CHROMA_DC_V){
        uint16_t *dc=layer->pCbfDc+layer->iMbXyIndex;
        if(near->iTopAvail)top=type[up]==MB_TYPE_INTRA_PCM||((dc[up]>>kind)&1);
        if(near->iLeftAvail)left=type[-1]==MB_TYPE_INTRA_PCM||((dc[-1]>>kind)&1);
        unsigned coded=b.bin(c+left+2*top);dc[0]|=coded<<kind;return coded;
    }
    const uint8_t *at=nzc+g_kCacheNzcScanIdx[index];
    if(at[-8]!=0xff)top=at[-8]||type[g_kTopBlkInsideMb[index]?0:up]==MB_TYPE_INTRA_PCM;
    if(at[-1]!=0xff)left=at[-1]||type[g_kLeftBlkInsideMb[index]?0:-1]==MB_TYPE_INTRA_PCM;
    return b.bin(c+left+2*top);
}

int32_t ParseResidualBlockCabac8x8(PWelsNeighAvail,uint8_t *nzc,SBitStringAux*,int32_t index,int32_t,const uint8_t *scan,int32_t kind,
    short *out,uint8_t qp,PWelsDecoderContext ctx)
{
    int32_t list=0;GetMbResProperty(&list,&kind,false);
    const uint16_t *scale=ctx->bUseScalingList?ctx->pDequant_coeff8x8[list-6][qp]:g_kuiDequantCoeff8x8[qp];
    uint8_t at[64];Bins b(ctx->pCabacDecEngine);PWelsCabacCtx c=ctx->pCabacCtx;
    unsigned n=Positions<true>(b,c+NEW_CTX_OFFSET_MAP_8x8,c+NEW_CTX_OFFSET_LAST_8x8,63,at);
    Levels levels={c+NEW_CTX_OFFSET_ONE_8x8,c+NEW_CTX_OFFSET_ABS_8x8,4,1,0};
    for(int i=0;i<4;i++)nzc[g_kCacheNzcScanIdx[index+i]]=(uint8_t)n;
    int up=qp/6,down=6-up;
    while(n--){
        int i=scan[at[n]];int32_t v=levels.next(b)*scale[i];
        out[i]=up>=6?v*(1<<(up-6)):(v+(1<<(down-1)))>>down;
    }
    return b.done();
}
int32_t ParseResidualBlockCabac(PWelsNeighAvail near,uint8_t *nzc,SBitStringAux*,int32_t index,int32_t,const uint8_t *scan,int32_t kind,
    short *out,uint8_t qp,PWelsDecoderContext ctx)
{
    int32_t list=0;GetMbResProperty(&list,&kind,false);
    const uint16_t *scale=ctx->bUseScalingList?ctx->pDequant_coeff4x4[list][qp]:g_kuiDequantCoeff[qp];
    uint8_t &count=nzc[g_kCacheNzcScanIdx[index]];Bins b(ctx->pCabacDecEngine);
    if(!Coded(b,near,nzc,index,kind,ctx)){count=0;return b.done();}
    uint8_t at[16];PWelsCabacCtx c=ctx->pCabacCtx;
    unsigned n=Positions<false>(b,c+NEW_CTX_OFFSET_MAP+g_kBlockCat2CtxOffsetMap[kind],c+NEW_CTX_OFFSET_LAST+g_kBlockCat2CtxOffsetLast[kind],g_kMaxPos[kind],at);
    Levels levels={c+NEW_CTX_OFFSET_ONE+g_kBlockCat2CtxOffsetOne[kind],c+NEW_CTX_OFFSET_ABS+g_kBlockCat2CtxOffsetAbs[kind],g_kMaxC2[kind],1,0};
    count=(uint8_t)n;
    bool lumaDc=kind==I16_LUMA_DC,chromaDc=kind==CHROMA_DC_U||kind==CHROMA_DC_V;
    while(n--){
        int i=scan[at[n]];int32_t v=levels.next(b);
        out[i]=lumaDc||chromaDc?v:ctx->bUseScalingList?(v*scale[i]+8)>>4:v*scale[i&7];
    }
    if(lumaDc)WelsLumaDcDequantIdct(out,qp,ctx);
    else if(chromaDc){
        WelsChromaDcIdct(out);
        for(int i=0;i<4;i++)out[scan[i]]=(int16_t)((int64_t)out[scan[i]]*scale[0]>>(ctx->bUseScalingList?5:1));
    }
    return b.done();
}
