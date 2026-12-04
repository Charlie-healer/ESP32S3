package com.friday.motonav;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.function.BooleanSupplier;
import java.util.concurrent.CancellationException;

/** Weighted median-cut of the actual SDK pixels. No material classification, blur or theme palette. */
public final class OriginalMapColors {
    public static final class Result {
        public final byte[] indices;
        public final int[] palette;
        Result(byte[] indices,int[] palette){this.indices=indices;this.palette=palette;}
    }
    private static void cancelled(BooleanSupplier stop) {
        if(Thread.currentThread().isInterrupted() || stop.getAsBoolean())throw new CancellationException();
    }
    private static int key(int c){return ((c>>>19)&31)<<10 | ((c>>>11)&31)<<5 | ((c>>>3)&31);}
    private static int component(int k,int axis){return (k >>> (10-axis*5))&31;}
    private static final class Box {
        Integer[] keys; int axis,range,total;
        Box(Integer[] keys,int[] hist){this.keys=keys;
            for(int a=0;a<3;a++){
                int lo=31,hi=0;
                for(int k:keys){int v=component(k,a);lo=Math.min(lo,v);hi=Math.max(hi,v);}
                if(hi-lo>range){range=hi-lo;axis=a;}
            }
            for(int k:keys)total+=hist[k];
        }
    }
    public static Result quantize(int[] raw,BooleanSupplier stop){return quantize(raw,stop,16);}

    /**
     * 箱内的加权平方误差 —— 这才是「把这个箱拆开能减少多少颜色误差」的度量。
     * v8.3.52 之前用的是 `range * sqrt(total)`：绿地/彩标这类**像素极少但跨度很大**的颜色
     * 会被反复优先劈开，14 个槽里 9 个全给了几十个像素的绿渐变，白底只分到 2 个槽，
     * 道路黄、水蓝、POI 红全部并进背景 —— 圆屏上看着就跟高德默认配色不是一回事。
     * 换成 SSE 后同一张图平均色差 15.0 → 4.3，绿/蓝/红/黄都能各占一个槽。
     */
    private static double sse(Integer[] keys,int[] hist){
        long tot=0;double sr=0,sg=0,sb=0;
        for(int k:keys){int w=hist[k];tot+=w;sr+=component(k,0)*w;sg+=component(k,1)*w;sb+=component(k,2)*w;}
        if(tot<=0)return 0;
        double mr=sr/tot,mg=sg/tot,mb=sb/tot,s=0;
        for(int k:keys){
            int w=hist[k];
            double dr=component(k,0)-mr,dg=component(k,1)-mg,db=component(k,2)-mb;
            s+=w*(dr*dr+dg*dg+db*db);
        }
        return s;
    }

    private static double sseRange(double[] c,double[] r,double[] g,double[] b,
                                   double[] rr,double[] gg,double[] bb,int a,int e){
        double w=c[e]-c[a];
        if(w<=0)return 0;
        double sr=r[e]-r[a],sg=g[e]-g[a],sb=b[e]-b[a];
        return (rr[e]-rr[a]-sr*sr/w)+(gg[e]-gg[a]-sg*sg/w)+(bb[e]-bb[a]-sb*sb/w);
    }

    /** 在已按 axis 分量排序的 keys 上找误差最小的切点（前缀和，O(n)）。
     *  老做法按「像素数中位」切，面积大的白底总被对半分，彩色区根本没机会独立成箱。 */
    private static int bestCut(Integer[] keys,int[] hist,int axis){
        int n=keys.length;
        double[] c=new double[n+1],r=new double[n+1],g=new double[n+1],b=new double[n+1],
                 rr=new double[n+1],gg=new double[n+1],bb=new double[n+1];
        for(int i=0;i<n;i++){
            int k=keys[i];double w=hist[k];
            double vr=component(k,0),vg=component(k,1),vb=component(k,2);
            c[i+1]=c[i]+w;r[i+1]=r[i]+vr*w;g[i+1]=g[i]+vg*w;b[i+1]=b[i]+vb*w;
            rr[i+1]=rr[i]+vr*vr*w;gg[i+1]=gg[i]+vg*vg*w;bb[i+1]=bb[i]+vb*vb*w;
        }
        int best=1;double bestSse=Double.MAX_VALUE;
        for(int cut=1;cut<n;cut++){
            if(component(keys[cut],axis)==component(keys[cut-1],axis))continue;
            double s=sseRange(c,r,g,b,rr,gg,bb,0,cut)+sseRange(c,r,g,b,rr,gg,bb,cut,n);
            if(s<bestSse){bestSse=s;best=cut;}
        }
        return best;
    }

    /**
     * v8.3.43 K 可调：原图模式要留两个槽给「路名」和「POI 图标」，
     * 剩下的 14 色才做中位切分。16 色全用来切分时，文字（占画面 1~2%）会被并进大色箱，
     * 圆屏上就变成和背景同色 —— 用户看到的就是「任何主题都没有 POI」。
     */
    public static Result quantize(int[] raw,BooleanSupplier stop,int K){
        if(raw.length==0)throw new IllegalArgumentException("Empty SDK image");
        if(K<2)K=2; else if(K>16)K=16;
        int[] hist=new int[32768];
        for(int i=0;i<raw.length;i++){if((i&16383)==0)cancelled(stop);hist[key(raw[i])]++;}
        ArrayList<Integer> used=new ArrayList<>();
        for(int k=0;k<hist.length;k++)if(hist[k]!=0)used.add(k);
        ArrayList<Box> boxes=new ArrayList<>();boxes.add(new Box(used.toArray(new Integer[0]),hist));
        while(boxes.size()<K){
            cancelled(stop);
            Box best=null;double bestSse=0;
            for(Box box:boxes){
                if(box.keys.length<2)continue;
                double s=sse(box.keys,hist);
                if(s>bestSse){bestSse=s;best=box;}
            }
            if(best==null)break;
            int axis=best.axis;
            Arrays.sort(best.keys,Comparator.comparingInt(k->component(k,axis)));
            int cut=bestCut(best.keys,hist,axis);
            boxes.remove(best);
            boxes.add(new Box(Arrays.copyOfRange(best.keys,0,cut),hist));
            boxes.add(new Box(Arrays.copyOfRange(best.keys,cut,best.keys.length),hist));
        }
        int[] palette=new int[16];byte[] lookup=new byte[32768];
        for(int i=0;i<boxes.size();i++){
            Box box=boxes.get(i);long r=0,g=0,b=0;
            for(int k:box.keys){long count=hist[k];r+=component(k,0)*count;g+=component(k,1)*count;b+=component(k,2)*count;lookup[k]=(byte)i;}
            int rr=(int)((r+box.total/2)/box.total),gg=(int)((g+box.total/2)/box.total),bb=(int)((b+box.total/2)/box.total);
            palette[i]=(rr<<11)|(((gg<<1)|(gg>>>4))<<5)|bb;
        }
        for(int i=boxes.size();i<16;i++)palette[i]=palette[0];
        byte[] indices=new byte[raw.length];
        for(int i=0;i<raw.length;i++){if((i&16383)==0)cancelled(stop);indices[i]=lookup[key(raw[i])];}
        cancelled(stop);return new Result(indices,palette);
    }
}
