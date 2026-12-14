# Polysploit API Reference

## Build status

`status.json` in the repository root and next to the exe:

```json
{
  "polysploit_version": "2.01",
  "polytoria_version": "2.0.29",
  "status": "undetected",
  "notes": "",
  "download_url": ""
}
```

`status` is `undetected`, `detected` or `updating`. A `detected` build shows an error and closes. An `updating` build shows a warning and starts. `notes` replaces the default message text.

The GUI also reads the installed client version (`%APPDATA%\Polytoria\Client\<version>` or the running process folder) and warns when it differs from `polytoria_version`.

## Environment

| Function | Returns | Description |
|---|---|---|
| `identifyexecutor()` | `string` | Returns `"Polysploit"` |
| `getgenv()` | `table` | Returns the global environment table |
| `getrenv()` | `table` | Returns the global environment table (same as getgenv) |
| `getreg()` | `nil` | Stub |
| `getsenv()` | `nil` | Stub |

## Globals

| Global | Type | Description |
|---|---|---|
| `_VERSION` | `string` | `"Polysploit v2.01"` |
| `_SHARED` | `table` | Empty table shared across all script executions |

## Script loading

| Function | Returns | Description |
|---|---|---|
| `loadstring(source [, chunkname])` | `function` or `nil, error` | Compiles the source with `Luau.Compiler.dll` and loads the bytecode on the game state. Real compilation, no source rewriting. |

The compiler is loaded from the game folder first (for example `%APPDATA%\Polytoria\Client\2.0.29`), because it matches the Luau version of the client. If it is missing there, the app folder and the default search path are used.

## File I/O

All file operations are sandboxed to the `workspace\` directory next to `Injector.exe`. Path traversal is blocked.

| Function | Returns | Description |
|---|---|---|
| `readfile(path)` | `string, nil` or `nil, error` | Read file contents |
| `writefile(path, content)` | `boolean` | Write file (creates parent dirs) |
| `appendfile(path, content)` | `boolean` | Append to file (creates if missing) |
| `isfile(path)` | `boolean` | Check if path is a file |
| `isfolder(path)` | `boolean` | Check if path is a directory |
| `makefolder(path)` | `boolean` | Create directory (true if already exists) |
| `delfile(path)` | `boolean` | Delete file |
| `delfolder(path)` | `boolean` | Remove directory |
| `listfiles([path])` | `table` | List files in path (defaults to workspace root) |

## HTTP

| Function | Returns | Description |
|---|---|---|
| `httpget(url)` | `string` | GET request via WinHTTP |
| `httpupload(url [, data])` | `string` | POST request via WinHTTP |

## ENet traffic

Godot's ENet module sends UDP through `ws2_32` (`sendto`, `recvfrom`, `send`, `recv`). The DLL hooks these functions with MinHook and keeps the last 2000 datagrams in memory. Payloads are plain ENet: the client uses `ENetConnection` with `RangeCoder` compression (`Polytoria/scripts/network/NetworkInstance.cs` in the [client source](https://github.com/Polytoria/polytoria-game)). There is no encryption, but packets are compressed, so the captured bytes do not look like text.

Client channels: `0` reliable, `3` transforms, `4` reliable transforms.

| Function | Returns | Description |
|---|---|---|
| `enetstart()` | `boolean` | Install the socket hooks and start capture |
| `enetstop()` | `boolean` | Stop capture (hooks stay installed) |
| `enetclear()` | `boolean` | Drop the captured packets |
| `enetget([max])` | `table` | Up to `max` (default 50, cap 500) recent packets |
| `enetsendraw(data, ip, port)` | `number` | Send raw UDP bytes from the DLL's own socket; returns bytes sent or `-1` |

Each packet is a table: `dir` (`"out"`/`"in"`), `addr` (`"ip:port"`), `size`, `time` (ms tick), `data` (full bytes), `hex` (first 48 bytes), `peer`, `flags`, `cmd` (ENet header guess).

Example:

```lua
enetstart()
enetclear()
task.wait(5)
local p = enetget(100)
local out = {}
for i, v in ipairs(p) do
    out[#out + 1] = v.dir .. " " .. v.addr .. " len=" .. v.size .. " " .. v.hex
end
writefile("enet.txt", table.concat(out, "\n"))
return "packets=" .. #p
```

Known limits: outbound traffic is captured (observed server `78.46.41.76:5003`/`5006`), inbound was not seen yet. Packets stay compressed (`RangeCoder`), so reading them needs a decompressor.

## Client source

The client source is public: [Polytoria/polytoria-game](https://github.com/Polytoria/polytoria-game) (MPL-2.0). Tag `2.0.29` matches our client. Useful facts:

- Messages are serialized with MemoryPack (`scripts/utils/SerializeUtils.cs`), not encrypted.
- Scripts reach the client as bytecode: `NetRecvAllScripts` sends a Zstd + MemoryPack array of `{NetID, Bytecode}` on join (`scripts/network/syncs/NetworkScriptSync.cs`). `Source` is not synced.
- RPC methods use a `NetRpc` attribute; the numeric id is the sorted name order (`scripts/network/RpcDispatchRegistry.cs`).
- The join handshake sends an integrity signature (`IIntegrityCheck`, `scripts/datamodel/services/NetworkService.cs`). The implementation is not in the public tree.

## Clipboard

| Function | Returns | Description |
|---|---|---|
| `setclipboard(text)` | `boolean` | Copy text to clipboard |
| `toclipboard()` | `string` | Get clipboard text |

## Mouse & Input

| Function | Returns | Description |
|---|---|---|
| `mouse_move(x, y)` | - | Move cursor to screen coordinates |
| `mouse_get_position()` | `string` | Returns `"x,y"` |
| `mouse_click(button)` | - | Click: `0`=left, `1`=right, `2`=middle |
| `mouse_scroll(amount)` | - | Scroll wheel (amount * 120) |
| `mouse_lock(bool)` | - | Lock cursor to game window |
| `mouse_visible(bool)` | - | Show/hide cursor |

## Metatables

| Function | Returns | Description |
|---|---|---|
| `setreadonly(table, bool)` | `table` | Set table/userdata readonly flag |
| `make_writeable(table)` | `table` | Make table/userdata writable |
| `make_readonly(table)` | `table` | Make table/userdata readonly |
| `setrawmetatable(obj, metatable)` | `boolean` | Set object's metatable |
| `getrawmetatable(obj)` | `table` or `nil` | Get object's metatable |
| `hookmetamethod(obj, name, hook)` | `function` | Hook a metamethod (`__index`, `__namecall`, ...). Returns the old metamethod. |
| `getnamecallmethod()` | `string` or `nil` | Method name inside a `__namecall` hook |

## Closures

| Function | Returns | Description |
|---|---|---|
| `hookfunction(old, hook)` | `function` | Point every reference to `old` at `hook`; returns a copy that still runs the original body. Luau functions only (C functions are rejected). |
| `clonefunction(f)` | `function` | Copy of a Luau or C function |
| `islclosure(f)` | `boolean` | True for a Luau closure |
| `iscclosure(f)` | `boolean` | True for a C closure |
| `checkcaller()` | `boolean` | True when running inside the executor's own script thread |

## Scripts (UNC-standard names)

Scene-tree reads from the injected remote thread race the engine and fail-fast the game (`0xC0000409`). These functions marshal the dangerous part onto the game's main thread (lightweight window subclass, no D3D dependency), where the same reads are as safe as game scripts. The game briefly freezes while a call runs — normal.

| Function | Returns | Description |
|---|---|---|
| `getscripts()` | `table` | Array of all `Script`/`LocalScript`/`ModuleScript` instances in the DataModel (Workspace, ReplicatedStorage, ReplicatedFirst, StarterGui, StarterPack, StarterPlayer, Players). |
| `decompile(func [, filename])` | `string` | Function: built-in decompiler v2 — rebuilds `if/else`, `while`, `repeat`, numeric/`generic for`, calls and table constructors (no `goto` in Luau). Reads `Proto`/`TValue`/`TString` with the Luau 0.640 layout used by client 2.0.29. Also saves `.luau`/`.lua` to workspace. Script instance: returns its `.Source` read on the main thread. |
| `getscriptbytecode(func)` | `string` | Function: raw Luau bytecode (binary string). Script instance: `.Source` read on the main thread, recompiled to bytecode. Save via `writefile("dump.luau", getscriptbytecode(f))`. |

Example — dump every script's source to one file:

```lua
local scripts = getscripts()
print("scripts: " .. #scripts)
local out = {}
for i, s in ipairs(scripts) do
    local ok, src = pcall(decompile, s)
    out[#out + 1] = "-- ===== " .. tostring(s) .. "\n" .. (ok and src or "-- FAILED: " .. tostring(src)) .. "\n"
end
writefile("all_scripts.lua", table.concat(out, "\n"))
print("wrote all_scripts.lua")
```

Notes: `decompile`/`getscriptbytecode` on instances need readable `.Source` (else `Source not accessible`). Concurrent calls get `main thread busy`. `getscripts` caps at 100000 nodes / depth 128.

## Script logger (passive, no tree walking)

The DLL hooks the game's own `luau_load` (MinHook) on first successful init. Every script the game itself loads is saved to `workspace\autoload\` as `NNN_name.luau` (bytecode) + `NNN_name.lua` (decompiled source). Always on; limits: first 300 scripts, chunks < 2 MB, duplicates skipped (FNV-1a). Own executor loads (`=s`, `=menu`, `=enum`, `=src`) are never logged. Scripts loaded before injection are missed — use `getscripts()` for those instead of rejoining. |

## Unload

The `Unload` export stops the overlay, removes the hooks and keeps the module mapped. The injector no longer calls `FreeLibrary`: unmapping code that the game still uses (globals, window proc, D3D trampolines) crashed the client.

## FPS Cap

| Function | Returns | Description |
|---|---|---|
| `setfpscap(n)` | - | Cap FPS at `n`. `n <= 0` removes the limit. |
| `getfpscap()` | `number` | Current FPS cap value (`0` = uncapped) |

## Drawing API (D3D12 ImGui Overlay)

Polysploit includes a D3D12 hook-based drawing system using Dear ImGui. The overlay hooks `IDXGISwapChain::Present` and renders shapes each frame.

### Shape Types

| Shape | Properties |
|---|---|
| `Line` | `Visible`, `ZIndex`, `From` (Vector2), `To` (Vector2), `Color` (Color3), `Thickness`, `Transparency` |
| `Square` | `Visible`, `ZIndex`, `Position` (Vector2), `Size` (Vector2), `Color` (Color3), `Thickness`, `Filled`, `Transparency` |
| `Circle` | `Visible`, `ZIndex`, `Position` (Vector2), `Radius`, `Color` (Color3), `Thickness`, `Filled`, `NumSides`, `Transparency` |
| `Triangle` | `Visible`, `ZIndex`, `PointA/B/C` (Vector2), `Color` (Color3), `Thickness`, `Filled`, `Transparency` |
| `Text` | `Visible`, `ZIndex`, `Position` (Vector2), `Text` (string), `Color` (Color3), `Size`, `Center`, `Outline`, `Transparency` |

### Functions

| Function | Description |
|---|---|
| `Drawing.new(type)` | Create a new shape; `type` is one of `"Line"`, `"Square"`, `"Circle"`, `"Triangle"`, `"Text"` |
| `Drawing.clear()` | Remove all shapes |
| `Drawing.GetViewportSize()` | Returns `Vector2` with window size |

### Example

```lua
local line = Drawing.new("Line")
line.From = Vector2.new(100, 100)
line.To = Vector2.new(400, 100)
line.Color = Color3.new(1, 0, 0)
line.Thickness = 2
line.Visible = true

task.wait(5)
line:Remove()
```
