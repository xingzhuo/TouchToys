using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace TouchAssistant.Services;

// The fixture lineage belongs to the report name, never to the running image.
internal static class SmokeReportMetadata
{
    internal static string Serialize(string reportFile,string applicationVersion,object evidence)
    {
        var body=JsonSerializer.SerializeToNode(evidence) as JsonObject ??
            throw new System.ArgumentException("Smoke report evidence must serialize as an object.",nameof(evidence));
        body["Version"]=applicationVersion;
        body["TestCase"]=Path.GetFileNameWithoutExtension(reportFile);
        return body.ToJsonString();
    }

    internal static void Write(string directory,string reportFile,string applicationVersion,object evidence) =>
        File.WriteAllText(Path.Combine(directory,reportFile),Serialize(reportFile,applicationVersion,evidence));
}
