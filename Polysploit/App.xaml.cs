using System.Windows;

namespace Polysploit
{
    public partial class App : Application
    {
        public static BuildStatus Status { get; private set; } = new();

        protected override void OnStartup(StartupEventArgs e)
        {
            base.OnStartup(e);

            Status = BuildStatus.Load();

            if (Status.IsDetected)
            {
                string details = string.IsNullOrWhiteSpace(Status.Notes)
                    ? $"Polysploit {Status.PolysploitVersion} is detected by Polytoria {Status.PolytoriaVersion}. Do not use it. Wait for the next update."
                    : Status.Notes;
                MessageBox.Show(details, "Polysploit - detected", MessageBoxButton.OK, MessageBoxImage.Error);
                Shutdown();
                return;
            }

            if (Status.IsUpdating)
            {
                string details = string.IsNullOrWhiteSpace(Status.Notes)
                    ? $"Polytoria {Status.PolytoriaVersion} is not fully supported yet. Some functions can fail."
                    : Status.Notes;
                MessageBox.Show(details, "Polysploit - updating", MessageBoxButton.OK, MessageBoxImage.Warning);
            }
            else
            {
                // Compare the installed client with the version this build supports.
                string? gameVersion = GameInstall.DetectVersion();
                if (gameVersion != null && !GameInstall.Matches(gameVersion, Status.PolytoriaVersion))
                {
                    MessageBox.Show(
                        $"Installed Polytoria client is {gameVersion}, but Polysploit {Status.PolysploitVersion} supports {Status.PolytoriaVersion}. Some functions can fail. Wait for a Polysploit update.",
                        "Polysploit - version", MessageBoxButton.OK, MessageBoxImage.Warning);
                }
            }
        }
    }
}
