// SPDX-License-Identifier: GPL-2.0-only
namespace NekoDrop.Service;

/// <summary>
/// Realtek: monitor and inject only (no station, so CardCatalog runs these
/// cards on demand). Grammar: channel, width, --usb for the USB adapter, and
/// --country for chips that take it.
/// </summary>
public sealed class RealtekBackend : IVendorBackend
{
    public RadioVendor Vendor => RadioVendor.Realtek;
    public string VendorId => "10EC";
    /// <summary>TP-Link sells the RTL8832CU (C8852C die) under its own USB VID.</summary>
    public IReadOnlyList<string> UsbVendorIds { get; } = ["2357", "0BDA"];
    public IReadOnlyList<IChipModule> Chips { get; } = [new Rtl8852Chip(), new Rtl8821Chip(), new Rtl8852UsbChip(), new Rtl8821UsbChip(), new Rtl8851UsbChip(), new Rtw89Chip(), new Rtw8852aChip()];

    public IReadOnlyList<string> BuildArgs(IChipModule chip, RadioStart s)
    {
        var args = new List<string> { s.Channel.ToString(), "--width", s.Width.ToString() };
        args.AddRange(chip.ChipArgs(s));
        return args;
    }
}

/// <summary>RTL8852CE / RTL8852BE: winawdl's devourer radio (nekodrop-radio-rtl.exe).</summary>
public sealed class Rtl8852Chip : IChipModule
{
    public ChipKind Kind => ChipKind.Rtl8852;
    public RadioVendor Vendor => RadioVendor.Realtek;
    public string ExeName => "nekodrop-radio-rtl.exe";
    // winawdl_radio exits once awdld drops the pipe, after StopRxLoop() and HAXI DMA quiesce.
    public ChipTraits Traits { get; } = new() { Stop = RadioStop.ExitsOnPipeClose };
    /// <summary>Only awdld's side of the high-throughput mode reaches this card.</summary>
    public RadioOptions Supported(AdapterProfile profile) => RadioOptions.HighThroughput;
}

/// <summary>RTL8821CE (10EC:C821, Jaguar2 C8821C, 1T1R): the same devourer radio over
/// the register-proxy BAR2. No HE80 and one spatial stream (awdld -s 1); unlike the
/// USB sibling the PCIe radio is found by its instance ID, so it takes no --usb.</summary>
public sealed class Rtl8821Chip : IChipModule
{
    public ChipKind Kind => ChipKind.Rtl8821;
    public RadioVendor Vendor => RadioVendor.Realtek;
    public string ExeName => "nekodrop-radio-rtl.exe";
    public ChipTraits Traits { get; } = new() { Stop = RadioStop.ExitsOnPipeClose, SingleStream = true };
    public RadioOptions Supported(AdapterProfile profile) => RadioOptions.None;
    public RadioStart Adapt(RadioStart s) => s with { Width = s.Channel > 14 ? 40 : 20 };
}

/// <summary>RTL8832CU (USB, C8852C die): the same devourer radio, opening the adapter over WinUSB.</summary>
public sealed class Rtl8852UsbChip : IChipModule
{
    public ChipKind Kind => ChipKind.Rtl8852Usb;
    public RadioVendor Vendor => RadioVendor.Realtek;
    public string ExeName => "nekodrop-radio-rtl.exe";
    // winawdl_radio exits once awdld drops the pipe, after StopRxLoop() and the TX URB quiesce.
    public ChipTraits Traits { get; } = new() { Stop = RadioStop.ExitsOnPipeClose };
    /// <summary>Only awdld's side of the high-throughput mode reaches this card.</summary>
    public RadioOptions Supported(AdapterProfile profile) => RadioOptions.HighThroughput;
    /// <summary>USB has no register BAR: the radio finds the adapter by its ID, in lower-case hex.</summary>
    public IEnumerable<string> ChipArgs(RadioStart s) =>
        ["--usb", $"{s.Profile.VendorId}:{s.Profile.DeviceId}".ToLowerInvariant()];
}

/// <summary>RTL8821CU (USB, 0BDA:C820, Jaguar2 C8821C): the same devourer radio over WinUSB,
/// 1T1R (SingleStream: awdld must announce one spatial stream). 5 GHz runs 40 MHz; 2.4 GHz
/// stays 20 MHz with the radio's default MCS7/20. High-throughput selects 1SS VHT MCS9
/// (VHT1SS_MCS9/40/SGI) at 40 MHz; the default 40 MHz rate is HT MCS7/40. The radio keeps
/// 62 hardware retries instead of the default 7 on every RTL8821CU start.</summary>
public sealed class Rtl8821UsbChip : IChipModule
{
    public ChipKind Kind => ChipKind.Rtl8821Usb;
    public RadioVendor Vendor => RadioVendor.Realtek;
    public string ExeName => "nekodrop-radio-rtl.exe";
    // winawdl_radio exits once awdld drops the pipe, after StopRxLoop() and the TX URB quiesce.
    public ChipTraits Traits { get; } = new() { Stop = RadioStop.ExitsOnPipeClose, SingleStream = true };
    public RadioOptions Supported(AdapterProfile profile) => RadioOptions.HighThroughput;
    public RadioStart Adapt(RadioStart s) => s with { Width = s.Channel > 14 ? 40 : 20 };
    /// <summary>USB has no register BAR: the radio finds the adapter by its ID, in lower-case hex.
    /// The USB radio's "auto" rate is HT MCS7/20, so a 40 MHz start names MCS7/40 itself.</summary>
    public IEnumerable<string> ChipArgs(RadioStart s)
    {
        var args = new List<string> { "--usb", $"{s.Profile.VendorId}:{s.Profile.DeviceId}".ToLowerInvariant(),
                                      "--retries", "62" };
        if (s.Channel > 14 && s.Width == 40)
            args.AddRange(["--data-rate", s.HighThroughput ? "VHT1SS_MCS9/40/SGI" : "MCS7/40"]);
        return args;
    }
}

/// <summary>RTL8851BU (USB, 0BDA:B851, AX 1SS): native 8851B BB/RF through the
/// Kestrel USB daemon. On-demand only; MI_00 remains with Windows Bluetooth.</summary>
public sealed class Rtl8851UsbChip : IChipModule
{
    public ChipKind Kind => ChipKind.Rtl8851Usb;
    public RadioVendor Vendor => RadioVendor.Realtek;
    public string ExeName => "nekodrop-radio-rtl.exe";
    public ChipTraits Traits { get; } = new() { Stop = RadioStop.ExitsOnPipeClose, SingleStream = true };
    public RadioOptions Supported(AdapterProfile profile) => RadioOptions.HighThroughput;
    public IEnumerable<string> ChipArgs(RadioStart s) =>
        ["--usb", $"{s.Profile.VendorId}:{s.Profile.DeviceId}".ToLowerInvariant(), "--retries", "62"];
}

/// <summary>RTL8922AE (rtw89radio/): takes --country when known.</summary>
public sealed class Rtw89Chip : IChipModule
{
    public ChipKind Kind => ChipKind.Rtw89;
    public RadioVendor Vendor => RadioVendor.Realtek;
    public string ExeName => "nekodrop-radio-rtw89.exe";
    // Orderly HAXI/DMA and firmware power-down before the Windows driver gets the card.
    public ChipTraits Traits { get; } = new() { Stop = RadioStop.QuitCheckExit };
    public RadioOptions Supported(AdapterProfile profile) => RadioOptions.HighThroughput;
    public IEnumerable<string> ChipArgs(RadioStart s) => s.FirmwareCountry is { } c ? ["--country", c] : [];
}

/// <summary>
/// RTL8852AE M1 (rtw89radio/ AX daemon, nekodrop-radio-rtw8852a.exe): fixed
/// 2.4 GHz channel 6 at 20 MHz, legacy single stream, static worldwide TX power.
/// The daemon takes only the channel and `--width 20`: no --country (regulatory/
/// TPC/SAR are not applied; --country would only warn), no --he80, no --aggregate,
/// no --sta-config and no Block Ack flag. It always uses its built-in safe coex
/// 0x7ef + WONLY grant, so the start is narrowed here regardless of settings.
/// </summary>
public sealed class Rtw8852aChip : IChipModule
{
    public ChipKind Kind => ChipKind.Rtw8852a;
    public RadioVendor Vendor => RadioVendor.Realtek;
    public string ExeName => "nekodrop-radio-rtw8852a.exe";
    // The AX daemon takes "quit" on stdin, checks the exit code and powers the card off.
    public ChipTraits Traits { get; } = new() { Stop = RadioStop.QuitCheckExit, SingleStream = true };
    public RadioOptions Supported(AdapterProfile profile) => RadioOptions.None;
    /// <summary>Every requested channel (peer, saved pin or fallback) starts on 6.</summary>
    public int ChannelFor(int channel, string? country) => 6;
    public RadioStart Adapt(RadioStart s) => s with
    {
        Channel = 6,
        Width = 20,
        HighThroughput = false,
        Aggregate = false,
        FastUnlock = false,
        CoexPlan = false,
        BtCoexBalanced = false,
        StaConf = null,
        Country = "",
        AwdlHe80Off = true,
    };
}
