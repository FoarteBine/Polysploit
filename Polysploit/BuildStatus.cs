using System.IO;
using System.Text.Json;

namespace Polysploit
{
    /// <summary>Version and detection status of this build, read from status.json.</summary>
    public sealed class BuildStatus
    {
        public string PolysploitVersion { get; init; } = "2.01";
        public string PolytoriaVersion { get; init; } = "unknown";
        public string Status { get; init; } = "undetected";
        public string Notes { get; init; } = "";
        public string DownloadUrl { get; init; } = "";

        public bool IsDetected => Status.Equals("detected", StringComparison.OrdinalIgnoreCase);
        public bool IsUpdating => Status.Equals("updating", StringComparison.OrdinalIgnoreCase);

        public string StatusText => IsDetected ? "detected" : IsUpdating ? "updating" : "undetected";

        public static BuildStatus Load()
        {
            try
            {
                string path = Path.Combine(AppContext.BaseDirectory, "status.json");
                if (!File.Exists(path))
                    return new BuildStatus();

                using var doc = JsonDocument.Parse(File.ReadAllText(path));
                var r = doc.RootElement;
                return new BuildStatus
                {
                    PolysploitVersion = Str(r, "polysploit_version", "2.01"),
                    PolytoriaVersion = Str(r, "polytoria_version", "unknown"),
                    Status = Str(r, "status", "undetected"),
                    Notes = Str(r, "notes", ""),
                    DownloadUrl = Str(r, "download_url", ""),
                };
            }
            catch
            {
                return new BuildStatus();
            }
        }

        private static string Str(JsonElement root, string name, string fallback)
        {
            foreach (var p in root.EnumerateObject())
            {
                if (p.Name.Equals(name, StringComparison.OrdinalIgnoreCase) &&
                    p.Value.ValueKind == JsonValueKind.String)
                {
                    string? v = p.Value.GetString();
                    if (!string.IsNullOrWhiteSpace(v)) return v!;
                }
            }
            return fallback;
        }
    }
}
