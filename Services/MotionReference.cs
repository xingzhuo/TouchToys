using System;
using System.IO;
using System.Threading.Tasks;
using Windows.Media.Editing;

namespace TouchAssistant.Services;

internal static class MotionReference
{
    internal static async Task ExtractAsync(string input, string output)
    {
        Directory.CreateDirectory(output);
        var file = await Windows.Storage.StorageFile.GetFileFromPathAsync(input);
        var clip = await MediaClip.CreateFromFileAsync(file);
        var composition = new MediaComposition(); composition.Clips.Add(clip);
        File.WriteAllText(Path.Combine(output, "duration.txt"), clip.OriginalDuration.ToString());
        for (int i = 0; i < 24; i++)
        {
            using var image = await composition.GetThumbnailAsync(TimeSpan.FromTicks(clip.OriginalDuration.Ticks * i / 24), 640, 0, VideoFramePrecision.NearestFrame);
            using var stream = image.AsStreamForRead(); using var dest = File.Create(Path.Combine(output, $"frame-{i:00}.jpg")); await stream.CopyToAsync(dest);
        }
    }
}
