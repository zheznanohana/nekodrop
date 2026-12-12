// SPDX-License-Identifier: GPL-2.0-only
using System.IO;
using System.Text.Json.Nodes;

namespace NekoDrop;

public sealed partial class App
{
    readonly RustDesktop? _desktop;
    readonly Dictionary<string, RustProtocol> _remote = [];
    bool _recovering;

    public App() : this(null) { }

    internal App(RustDesktop? desktop)
    {
        _desktop = desktop;
        Settings = Settings.Load(desktop);
        Protocols = new ProtocolHost(ProtocolCatalog.Create().Select(s => DesktopSpec(s)));
        if (desktop is null) return;
        desktop.Frame += frame => Dispatcher.BeginInvoke(() => DesktopFrame(frame));
        if (File.Exists(Path.Combine(desktop.Root, "nekodrop-airdrop.exe")))
        {
            var air = new RustProtocol(desktop, "airdrop");
            _remote.Add("airdrop", air);
            Engine.Remote = air;
            air.Event += DispatchEngine;
            air.Log += EngineLog;
        }
    }

    // Select one owner at registration. A mid-transfer failure must never
    // activate a second implementation on the same ports.
    ProtocolSpec DesktopSpec(ProtocolSpec spec, PluginBridgeEngine? plugin = null)
    {
        ProtocolSpec Unavailable(string reason) => spec with
        {
            Detect = () => Readiness.No(reason),
            Create = () => throw new InvalidOperationException(reason)
        };
        if (_desktop is null) return Unavailable("requires nekodrop-cli.exe");
        var probe = new RustProtocol(_desktop, spec.Name, plugin);
        string binary = plugin is null ? probe.WireName : "plugin-host";
        if (!File.Exists(Path.Combine(_desktop.Root, $"nekodrop-{binary}.exe")))
            return Unavailable($"requires nekodrop-{binary}.exe");
        if (plugin is not null && !Path.GetFullPath(PluginHost.Root).Equals(
                Path.Combine(_desktop.Root, "plugins"), StringComparison.OrdinalIgnoreCase))
            return Unavailable("plugin directory must match the Rust core");
        return spec with
        {
            Detect = () => Readiness.Yes,
            Resident = spec.Name == XiaomiShareEngine.Protocol,
            Create = () =>
            {
                var adapter = new RustProtocol(_desktop, spec.Name, plugin);
                if (spec.Name == XiaomiShareEngine.Protocol)
                {
                    adapter.Preview = Xiaomi;
                    Xiaomi.Event += DispatchEngine;
                    Xiaomi.Log += EngineLog;
                }
                _remote[adapter.WireName] = adapter;
                return adapter;
            }
        };
    }

    void DesktopFrame(JsonObject frame)
    {
        if (_quitting) return;
        try
        {
            var kind = (string?)frame["event"];
            if (kind is "daemon.disconnected" or "runtime.resync")
            {
                _ = RecoverDesktopAsync();
                return;
            }
            if (frame["protocol"] is not JsonValue key || !key.TryGetValue<string>(out var wire) ||
                !_remote.TryGetValue(wire, out var engine)) return;
            if (kind == "protocol.started") { engine.Started(); return; }
            if (kind == "protocol.stopped") { DropRemote(engine); return; }
            if (kind == "protocol.failed")
            {
                var reason = (string?)frame["data"]?["reason"];
                EngineLog($"Rust {wire}: worker startup failed{(string.IsNullOrEmpty(reason) ? "" : $" ({reason})")}");
                return;
            }
            if (frame["data"] is not JsonObject data) return;
            if (kind == "protocol.log") { EngineLog((string?)data["line"] ?? ""); return; }
            if (kind == "plugin.call") engine.Call(data);
            if (kind == "protocol.event") engine.Receive(data);
        }
        catch (Exception e) when (e is InvalidOperationException or FormatException)
        {
            EngineLog($"Rust event: {e.Message}");
        }
    }

    void DispatchEngine(JsonObject o)
    {
        if (Dispatcher.CheckAccess()) OnEngine(o);
        else _ = Dispatcher.BeginInvoke(() => OnEngine(o));
    }

    void DropRemote(RustProtocol engine)
    {
        if (engine.Name == "airdrop") { OnEngine(new() { ["event"] = "airdrop-stopped" }); return; }
        if (Plugins.ForProtocol(engine.Name) is { } plugin)
        {
            plugin.DesktopStopped();
            CloseModuleDialog(plugin);
        }
        var spec = Protocols.Specs.FirstOrDefault(s => s.Name == engine.Name);
        if (spec is not null) DropProtocol(spec.OwnsRequest, spec.OwnsPeer, spec.Name);
    }

    async Task RecoverDesktopAsync()
    {
        if (_recovering || _quitting || _desktop is null) return;
        _recovering = true;
        try
        {
            foreach (var engine in _remote.Values.ToArray()) DropRemote(engine);
            for (int delay = 250; !_quitting; delay = Math.Min(delay * 2, 10000))
            {
                await Task.Delay(delay);
                if (_quitting) return;
                if (!await _desktop.Request("ping", new())) continue;
                foreach (var engine in _remote.Values.ToArray())
                    if (engine.Active && !_quitting) await engine.RestoreAsync();
                if (await _desktop.Request("ping", new())) break;
            }
        }
        finally { _recovering = false; }
    }

    internal async Task<RustProtocol?> BeginXiaomiPreviewAsync()
    {
        if (Protocols.Get(XiaomiShareEngine.Protocol) is not RustProtocol remote) return null;
        if (await remote.HoldAsync()) return remote;
        remote.Release();
        ApplyMta();
        throw new IOException("Xiaomi receiver did not stop");
    }

    internal async Task<bool> HoldPluginAsync(PluginBridgeEngine plugin, bool hold)
    {
        if (Protocols.Get(plugin.Protocol) is RustProtocol remote)
        {
            if (hold) return await remote.HoldAsync();
            remote.Release();
            remote.Apply(Settings);
        }
        else if (Protocols.Get(plugin.Protocol) == plugin)
            await Task.Run(() => plugin.Hold(hold, Settings));
        return true;
    }
}
