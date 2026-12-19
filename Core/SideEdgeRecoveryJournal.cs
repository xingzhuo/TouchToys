using System.IO;

namespace TouchAssistant.Core;

internal static class SideEdgeRecoveryJournal
{
    internal const string FileName = "side-edge-restore.json";

    internal static bool StandalonePath(bool supervisorRecord,bool otherResourceRecords,bool sideEdgeRecord)=>
        !supervisorRecord&&!otherResourceRecords&&sideEdgeRecord;

    internal static void RequireRegularFile(string directory)
    {
        if(IsRedirected(directory,Path.Combine(directory,FileName)))
            throw new IOException("Invalid side-edge journal path.");
    }

    // Older releases wrote exactly "{}" after restoring the last entry.
    // All other contents, unexpected file types and read failures still
    // require the normal recovery admission.
    internal static bool NeedsRecovery(string directory)
    {
        try
        {
            var path = Path.Combine(directory, FileName);
            if (IsRedirected(directory, path)) return true;
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            return stream.Length != 2 || stream.ReadByte() != '{' || stream.ReadByte() != '}' ||
                stream.ReadByte() != -1;
        }
        catch (FileNotFoundException) { return false; }
        catch (DirectoryNotFoundException) { return false; }
        catch { return true; }
    }

    // Only the existing exclusive writer clears its verified-restored record.
    internal static void ClearRestored(string directory)
    {
        var path = Path.Combine(directory, FileName);
        try
        {
            if (IsRedirected(directory, path)) throw new IOException("Invalid side-edge recovery journal path.");
            File.Delete(path);
        }
        catch (FileNotFoundException) { }
        catch (DirectoryNotFoundException) { }
    }

    private static bool IsRedirected(string directory, string path) =>
        (File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0 ||
        (File.GetAttributes(path) & (FileAttributes.ReparsePoint | FileAttributes.Directory)) != 0;
}