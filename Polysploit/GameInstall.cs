using System.Diagnostics;
using System.IO;

namespace Polysploit
{
    /// <summary>Finds Polytoria install folders and the version of the running client.</summary>
    public static class GameInstall
    {
        /// <summary>Root folder of installed clients: %APPDATA%\Polytoria\Client.</summary>
        public static string ClientRoot =>
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Polytoria", "Client");

        /// <summary>Folders of running clients first, then installed version folders (newest first).</summary>
        public static List<string> Directories()
        {
            var result = new List<string>();
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            foreach (uint pid in InjectorClient.GameProcessIds())
            {
                string? dir = ProcessDirectory(pid);
                if (dir != null && seen.Add(dir)) result.Add(dir);
            }

            try
            {
                var installed = Directory.GetDirectories(ClientRoot)
                    .OrderByDescending(d => ParseVersion(Path.GetFileName(d)))
                    .ThenByDescending(d => Path.GetFileName(d), StringComparer.OrdinalIgnoreCase);
                foreach (var dir in installed)
                    if (seen.Add(dir)) result.Add(dir);
            }
            catch { }

            return result;
        }

        /// <summary>Version of the running client (folder name), or the newest installed one.</summary>
        public static string? DetectVersion()
        {
            foreach (uint pid in InjectorClient.GameProcessIds())
            {
                string? dir = ProcessDirectory(pid);
                string? name = dir == null ? null : Path.GetFileName(dir);
                if (!string.IsNullOrEmpty(name)) return name;
            }

            return Directories()
                .Select(Path.GetFileName)
                .FirstOrDefault(n => !string.IsNullOrEmpty(n));
        }

        public static bool Matches(string? a, string? b)
        {
            return ParseVersion(a ?? "") is Version va &&
                   ParseVersion(b ?? "") is Version vb &&
                   va == vb;
        }

        private static Version ParseVersion(string? text)
        {
            string name = (text ?? "").Trim();
            return Version.TryParse(name, out var v) ? v : new Version(0, 0);
        }

        private static string? ProcessDirectory(uint pid)
        {
            try
            {
                using var p = Process.GetProcessById((int)pid);
                string? path = p.MainModule?.FileName;
                return string.IsNullOrEmpty(path) ? null : Path.GetDirectoryName(path);
            }
            catch
            {
                return null;
            }
        }
    }
}
