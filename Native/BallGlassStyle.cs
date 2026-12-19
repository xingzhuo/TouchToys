using System;
using System.Buffers.Binary;
using System.IO;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;
[StructLayout(LayoutKind.Sequential)]
internal struct BallGlassStyle {
    internal float BlurLod,BlurMix,RefractionDip,Dispersion,Transparency,TintR,TintG,TintB,Highlight,Shadow,RadiusDip,RimDip,InsetDip,Opacity;
    internal static BallGlassStyle? Decode(Guid token,byte[] bytes){
        if(token!=Guid.Empty||bytes.Length<1)throw new IOException("Invalid glass reservation.");
        if(bytes[0]==0&&bytes.Length==1)return null;
        if(bytes[0]!=1||bytes.Length!=57)throw new IOException("Invalid glass style payload.");
        float[] v=new float[14];
        for(int i=0;i<v.Length;i++){
            v[i]=BitConverter.Int32BitsToSingle(BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(1+i*4,4)));
            if(!float.IsFinite(v[i]))throw new IOException("Nonfinite glass style.");
        }
        return new(){BlurLod=v[0],BlurMix=v[1],RefractionDip=v[2],Dispersion=v[3],Transparency=v[4],TintR=v[5],TintG=v[6],TintB=v[7],Highlight=v[8],Shadow=v[9],RadiusDip=v[10],RimDip=v[11],InsetDip=v[12],Opacity=v[13]};
    }
}
