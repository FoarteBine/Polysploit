# Polysploit 2.01

| | |
|---|---|
| Polysploit version | 2.01 |
| Polytoria version | 2.0.29 |
| Status | undetected |

Status and version come from [`status.json`](status.json). The GUI reads the same file at start: `detected` shows a message and closes, `updating` shows a warning only. On start the GUI also compares the installed client version with `status.json` and warns when they differ.

Polysploit is a script executor for **Polytoria**. It injects a DLL into the target process, hooks the Luau VM, and exposes a custom Lua API for automation, drawing, and debugging.
<img width="956" height="613" alt="Polysploit 2.01" src="https://github.com/user-attachments/assets/d5516c5f-cd60-49bb-a8f1-f48672b7f035" />


## Client source

The client source is public: [Polytoria/polytoria-game](https://github.com/Polytoria/polytoria-game) (MPL-2.0). Tag `2.0.29` matches the client this build targets.

## Architecture

```
Polysploit.exe (WPF GUI)
  └── spawns --> Injector.exe (CLI)
                   └── injects --> Polysploitlib.dll (into target process)
                                    └── hooks --> Luau.VM.dll (runtime)
```

## Building

Requires Visual Studio 2022, Windows SDK 10.0, .NET 10.0 SDK.

Open `Polysploit.slnx` and build. Outputs go to `x64\Release\`:

| Project | Output |
|---|---|
| `Polysploit/` | `Polysploit.exe` (WPF GUI) |
| `Injector/` | `Injector.exe` (CLI host) |
| `Polysploitlib/` | `Polysploitlib.dll` (injected DLL) |

Place `Polysploitlib.dll` next to `Injector.exe`. The app takes `Luau.Compiler.dll` from the installed game folder (`%APPDATA%\Polytoria\Client\<version>`); it is not needed next to the app.

## Usage

### GUI
Run `Polysploit.exe`. Select a client from the list, write Lua code in the editor, execute.

### CLI
```
Injector.exe
  list              - show running clients
  attach            - inject DLL into un-attached clients
  execute <pid> <code> - run Lua code on a client
  unload            - unload DLL from all clients
  terminate         - kill all tracked clients
```

## Lua API

See [docs.md](docs.md) for full API reference.
