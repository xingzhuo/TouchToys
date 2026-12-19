using System;
using System.IO;
using System.Media;
namespace TouchAssistant.Native;
internal sealed class DialSound:IDisposable
{
    private SoundPlayer? player;private MemoryStream? wave;private long last;
    public void Tick()
    {
        long now=Environment.TickCount64;if(now-last<45)return;last=now;
        if(player==null){wave=new();using(var writer=new BinaryWriter(wave,System.Text.Encoding.ASCII,true)){
            const int rate=22050,samples=330;writer.Write(System.Text.Encoding.ASCII.GetBytes("RIFF"));writer.Write(36+samples*2);writer.Write(System.Text.Encoding.ASCII.GetBytes("WAVEfmt "));writer.Write(16);writer.Write((short)1);writer.Write((short)1);writer.Write(rate);writer.Write(rate*2);writer.Write((short)2);writer.Write((short)16);writer.Write(System.Text.Encoding.ASCII.GetBytes("data"));writer.Write(samples*2);
            var random=new Random(17);for(int i=0;i<samples;i++){double t=i/(double)rate;double sample=(.6*Math.Sin(2*Math.PI*1700*t)+.4*(random.NextDouble()*2-1))*Math.Exp(-i/45d)*.13;writer.Write((short)(sample*short.MaxValue));}}
            wave.Position=0;player=new SoundPlayer(wave);player.Load();}
        player.Play();
    }
    public void Dispose(){player?.Stop();player?.Dispose();wave?.Dispose();}
}
