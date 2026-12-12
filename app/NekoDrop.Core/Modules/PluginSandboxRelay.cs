// SPDX-License-Identifier: GPL-2.0-only
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace NekoDrop;

public sealed partial class PluginBridgeEngine
{
    // Narrow process boundary for Rust. Resolve the installed module locally.
    // Never accept a program path, capabilities or ACL grants from the worker.
    public static async Task<int> RunSandboxAsync(string id, string address, string prefix)
    {
        if (!ModuleSettings.IsId(id)) return 2;
        string dir = Path.Combine(AppContext.BaseDirectory, "plugins", id);
        var manifest = PluginManifest.Parse(File.ReadAllText(Path.Combine(dir, "plugin.json")));
        var file = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "nekodrop", "settings.json");
        var settings = File.Exists(file) ? JsonSerializer.Deserialize<Settings>(File.ReadAllText(file)) ?? throw new InvalidDataException() : new Settings();
        if (manifest.Id != id || settings.PluginsOff.Contains(id)) return 2;
        var engine = new PluginBridgeEngine(manifest, dir);
        engine.StartKey(settings);
        if (address.Length == 0 && !engine.RunsWithoutLan) return 2;
        if (engine.Launcher() is not { } launch) return 2;
        var start = new ProcessStartInfo(launch.Program) { WorkingDirectory = dir, UseShellExecute = false };
        foreach (var arg in launch.Args.Concat(new[] { "--address", address, "--name", settings.DeviceName,
                     "--folder", settings.SaveFolder, "--prefix", prefix, "--data", engine.DataFolder }))
            start.ArgumentList.Add(arg);
        using var worker = engine.StartWorker(start, settings);
        if (worker is null) return 1;
        var exit = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        worker.Exited += () => exit.TrySetResult();
        worker.Output += line =>
        {
            try
            {
                if (JsonNode.Parse(line) is not JsonObject msg) return;
                if ((string?)msg["event"] == "send" && (string?)msg["id"] is { } sendId &&
                    (string?)msg["state"] is "sent" or "done" or "declined" or "cancelled" or "failed")
                    engine._sent.Release(sendId);
                Console.WriteLine(msg.ToJsonString());
            }
            catch (Exception e) when (e is JsonException or InvalidOperationException or IOException) { }
        };
        try
        {
            foreach (var cmd in engine.StartCommands()) worker.WriteLine(cmd.ToJsonString());
            Console.WriteLine(JsonSerializer.Serialize(new { ready = true, denied = engine._denied }));
            worker.BeginReading();
            while (!worker.HasExited)
            {
                var read = Task.Run(Console.ReadLine);
                if (await Task.WhenAny(read, exit.Task) == exit.Task || await read is not { } line) break;
                var cmd = JsonNode.Parse(line)!.AsObject();
                if ((string?)cmd["do"] == "quit") break;
                if ((string?)cmd["do"] == "send")
                {
                    if (!engine.Allows(PluginPermissions.SendFiles)) return 2;
                    engine._sent.Grant((string)cmd["id"]!, cmd["files"]!.Deserialize<string[]>()!);
                }
                worker.WriteLine(line);
            }
            return 0;
        }
        finally
        {
            try
            {
                if (!worker.HasExited)
                {
                    try { worker.WriteLine("""{"do":"quit"}"""); } catch (Exception e) when (e is IOException or InvalidOperationException) { }
                    if (!worker.WaitForExit(700)) worker.Kill();
                }
            }
            finally { engine._sent.ReleaseAll(); }
        }
    }
}
