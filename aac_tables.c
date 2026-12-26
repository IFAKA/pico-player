/* Mac tool: makes aac_tables.h, the numbers aac.h needs (21 KB, in flash).
 * cc -O2 -ffp-contract=off aac_tables.c -o t && ./t > aac_tables.h */
#include <stdio.h>
static struct {
    float longwin[2][1024],shortwin[2][128];          /* rising halves: sine, Kaiser-Bessel */
    float pre[512*2],post[512*2],fft[256*2];          /* twiddles of the long transform */
    float pre_s[64*2],post_s[64*2];                   /* and of the short one */
    float tns_sin[24];                                /* 3 bit values, then 4 bit values */
    float pow43[256];
} tab,*a=&tab;
static void turn(float t,float *c,float *s){ /* cosine and sine of t whole turns, t >= 0 */
    int q=(int)(t*4+.5f);
    float r=(t-(float)q*.25f)*6.2831853f,r2=r*r;
    float sn=r*(1-r2/6*(1-r2/20*(1-r2/42*(1-r2/72))));
    float cs=1-r2/2*(1-r2/12*(1-r2/30*(1-r2/56*(1-r2/90))));
    switch(q&3){case 0:*c=cs;*s=sn;break; case 1:*c=-sn;*s=cs;break; case 2:*c=-cs;*s=-sn;break; default:*c=sn;*s=-cs;}
}
static void kbd_window(float *w,int half,float alpha){ /* Kaiser-Bessel derived, rising half */
    float sum=0;
    for(int pass=0;pass<2;pass++){
        float run=0;
        for(int p=0;p<=half;p++){
            float x=(float)(2*p-half)/(float)half,arg=3.14159265f*alpha*__builtin_sqrtf(1-x*x>0?1-x*x:0);
            float y=arg*arg*.25f,term=1,bessel=1;
            for(int k=1;k<40;k++){term*=y/(float)(k*k); bessel+=term;}
            run+=bessel;
            if(pass&&p<half)w[p]=__builtin_sqrtf(run/sum);
        }
        sum=run;
    }
}
static void transform_tables(float *pre,float *post,int m){
    for(int k=0;k<m/2;k++){
        float c,s;
        turn((float)(4*k+1)/(float)(8*m),&c,&s); pre[2*k]=c; pre[2*k+1]=-s;
        turn((float)k/(float)(2*m),&c,&s); post[2*k]=c/(float)m; post[2*k+1]=-s/(float)m;
    }
}
static void out(const char *name,const float *v,int rows,int n){
    printf(".%s={%s",name,rows>1?"{":"");
    for(int i=0;i<rows*n;i++)printf("%s%.8ef,%s",i&&i%n==0?"},{":"",(double)v[i],i%8==7?"\n":"");
    printf("%s},\n",rows>1?"}":"");
}
int main(void){
    for(int i=0;i<1024;i++){ float c; turn((float)(2*i+1)/8192,&c,&a->longwin[0][i]); }
    for(int i=0;i<128;i++){ float c; turn((float)(2*i+1)/1024,&c,&a->shortwin[0][i]); }
    kbd_window(a->longwin[1],1024,4); kbd_window(a->shortwin[1],128,6);
    transform_tables(a->pre,a->post,1024); transform_tables(a->pre_s,a->post_s,128);
    for(int i=0;i<256;i++){ float c,s; turn((float)i/512,&c,&s); a->fft[2*i]=c; a->fft[2*i+1]=-s; }
    for(int i=0;i<24;i++){ /* TNS reflection coefficients: sin(value * pi / (steps -+ 1)) */
        int bits=i<8?3:4,v=i<8?i:i-8; if(v>=1<<(bits-1))v-=1<<bits;
        float steps=(float)((1<<bits)+(v>=0?-1:1)),c,s;
        turn((float)(v<0?-v:v)/(2*steps),&c,&s); a->tns_sin[i]=v<0?-s:s;
    }
    a->pow43[1]=1;
    for(unsigned v=2;v<256;v++){ union{float f;unsigned u;}g={(float)v}; g.u=g.u/3+0x2a514067;
        for(int i=0;i<4;i++)g.f=(2*g.f+(float)v/(g.f*g.f))*(1.f/3);
        a->pow43[v]=(float)v*g.f; }
    printf("/* made by aac_tables.c */\nstatic const struct {\n"
        "    float longwin[2][1024],shortwin[2][128];          /* rising halves: sine, Kaiser-Bessel */\n"
        "    float pre[512*2],post[512*2],fft[256*2];          /* twiddles of the long transform */\n"
        "    float pre_s[64*2],post_s[64*2];                   /* and of the short one */\n"
        "    float tns_sin[24];                                /* 3 bit values, then 4 bit values */\n"
        "    float pow43[256];\n"
        "} aac_tab={\n");
    out("longwin",&a->longwin[0][0],2,1024);
    out("shortwin",&a->shortwin[0][0],2,128);
    out("pre",&a->pre[0],1,1024);
    out("post",&a->post[0],1,1024);
    out("fft",&a->fft[0],1,512);
    out("pre_s",&a->pre_s[0],1,128);
    out("post_s",&a->post_s[0],1,128);
    out("tns_sin",&a->tns_sin[0],1,24);
    out("pow43",&a->pow43[0],1,256);
    printf("};\n");
    return 0;
}
