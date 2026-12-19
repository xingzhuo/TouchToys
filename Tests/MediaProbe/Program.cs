using Windows.Media.Control;
using Windows.Graphics.Imaging;
var manager=await GlobalSystemMediaTransportControlsSessionManager.RequestAsync();
Console.WriteLine($"Sessions={manager.GetSessions().Count}; Current={manager.GetCurrentSession()?.SourceAppUserModelId}");
foreach(var s in manager.GetSessions()){
 try{var p=await s.TryGetMediaPropertiesAsync();Console.WriteLine($"App={s.SourceAppUserModelId}; Status={s.GetPlaybackInfo().PlaybackStatus}; TitleLength={p.Title?.Length}; Thumbnail={p.Thumbnail!=null}");
 if(p.Thumbnail!=null){using var stream=await p.Thumbnail.OpenReadAsync();Console.WriteLine($"Bytes={stream.Size}; Type={stream.ContentType}");var decoder=await BitmapDecoder.CreateAsync(stream);Console.WriteLine($"Image={decoder.PixelWidth}x{decoder.PixelHeight}");}}
 catch(Exception e){Console.WriteLine(e);}
}
