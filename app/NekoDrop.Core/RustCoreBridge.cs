// SPDX-License-Identifier: GPL-2.0-only
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;

namespace NekoDrop;

/// <summary>
/// Lightweight JSON-CLI bridge from the WPF client / NekoDrop.Core to the native Rust
/// <c>nekodrop-cli.exe</c> (<c>nekodrop-core</c> crate: updater, store verification,
/// AppContainer sandbox derivation, and service status queries).
/// </summary>
public static class RustCoreBridge
{
    public sealed record SandboxInfo(string ModuleId, string ContainerName, string? ContainerSid);

    public static string? Binary()
    {
        var root = AppContext.BaseDirectory;
        string[] candidates =
        [
            Path.Combine(root, "nekodrop-cli.exe"),
            Path.GetFullPath(Path.Combine(root, @"..\..\..\..\..\rust\target\release\nekodrop-cli.exe")),
            Path.GetFullPath(Path.Combine(root, @"..\..\..\..\..\rust\target\debug\nekodrop-cli.exe")),
        ];
        foreach (var path in candidates)
        {
            if (File.Exists(path)) return path;
        }
        return null;
    }

    public static async Task<JsonNode?> RunJsonAsync(string[] args, TimeSpan timeout, CancellationToken ct = default)
    {
        var exe = Binary();
        if (exe is null) return null;

        var start = new ProcessStartInfo(exe)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8,
        };
        foreach (var a in args) start.ArgumentList.Add(a);

        using var proc = Process.Start(start);
        if (proc is null) return null;

        using var cts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        cts.CancelAfter(timeout);
        try
        {
            var output = await proc.StandardOutput.ReadToEndAsync(cts.Token).ConfigureAwait(false);
            await proc.WaitForExitAsync(cts.Token).ConfigureAwait(false);
            if (proc.ExitCode != 0 || string.IsNullOrWhiteSpace(output)) return null;
            return JsonNode.Parse(output);
        }
        catch (Exception e) when (e is OperationCanceledException or JsonException or IOException)
        {
            try { if (!proc.HasExited) proc.Kill(entireProcessTree: true); } catch (Exception) { }
            return null;
        }
    }

    public static async Task<SandboxInfo?> DeriveSandboxInfoAsync(string moduleId, CancellationToken ct = default)
    {
        var node = await RunJsonAsync(["sandbox-info", moduleId], TimeSpan.FromSeconds(5), ct).ConfigureAwait(false);
        if (node is not JsonObject obj) return null;
        var cname = (string?)obj["containerName"];
        if (string.IsNullOrEmpty(cname)) return null;
        return new SandboxInfo(moduleId, cname, (string?)obj["containerSid"]);
    }

    public static async Task<JsonNode?> QueryServiceStatusAsync(CancellationToken ct = default) =>
        await RunJsonAsync(["status"], TimeSpan.FromSeconds(5), ct).ConfigureAwait(false);

    /// <summary>
    /// Persistent JSON-Lines RPC session to <c>nekodrop-cli.exe daemon</c> so the UI shell
    /// can call <c>nekodrop-core</c> repeatedly without spawning a new process per request.
    /// </summary>
    public sealed class DaemonSession : IDisposable
    {
        readonly Process _proc;
        readonly SemaphoreSlim _gate = new(1, 1);
        long _nextId;

        DaemonSession(Process proc) => _proc = proc;

        public static DaemonSession? Start()
        {
            var exe = Binary();
            if (exe is null) return null;
            var start = new ProcessStartInfo(exe)
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardInputEncoding = new UTF8Encoding(false),
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8,
            };
            start.ArgumentList.Add("daemon");
            var proc = Process.Start(start);
            return proc is null ? null : new DaemonSession(proc);
        }

        public async Task<JsonNode?> CallAsync(string method, JsonObject? parameters = null, CancellationToken ct = default)
        {
            await _gate.WaitAsync(ct).ConfigureAwait(false);
            try
            {
                if (_proc.HasExited) return null;
                var id = Interlocked.Increment(ref _nextId);
                var req = new JsonObject
                {
                    ["id"] = id,
                    ["method"] = method,
                    ["params"] = parameters ?? new JsonObject(),
                };
                await _proc.StandardInput.WriteLineAsync(req.ToJsonString().AsMemory(), ct).ConfigureAwait(false);
                await _proc.StandardInput.FlushAsync(ct).ConfigureAwait(false);
                var line = await _proc.StandardOutput.ReadLineAsync(ct).ConfigureAwait(false);
                return string.IsNullOrWhiteSpace(line) ? null : JsonNode.Parse(line);
            }
            catch (Exception e) when (e is IOException or JsonException or OperationCanceledException)
            {
                return null;
            }
            finally
            {
                _gate.Release();
            }
        }

        public void Dispose()
        {
            try
            {
                if (!_proc.HasExited)
                {
                    _proc.StandardInput.WriteLine("{\"id\":0,\"method\":\"quit\"}");
                    _proc.StandardInput.Flush();
                    if (!_proc.WaitForExit(1500)) _proc.Kill(entireProcessTree: true);
                }
            }
            catch (Exception) { }
            _proc.Dispose();
            _gate.Dispose();
        }
    }
}
