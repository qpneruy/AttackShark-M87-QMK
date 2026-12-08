using HidSharp;
using RGB.NET.Core;

namespace Artemis.Plugins.Devices.AttackSharkM87;

/// <summary>
/// Sends 92-LED color updates to the AttackShark M87 over USB Raw HID (Usage Page 0xFF60).
/// </summary>
public sealed class M87UpdateQueue : UpdateQueue
{
    private const int LedCount = 92;
    private const int ReportSize = 33; // Report ID 0x00 + 32-byte QMK Raw HID payload
    private const int MaxLedsPerPacket = 9;
    private const byte CmdStreamRgb = 0x24;
    private const byte CmdModeEnable = 0x25;
    private const byte CmdModeDisable = 0x26;
    private const long KeepAliveIntervalMs = 1500;

    private readonly HidStream _stream;
    private readonly object _txLock = new();
    private readonly byte[] _lastRgb = new byte[LedCount * 3];
    private readonly bool[] _dirty = new bool[LedCount];
    private readonly byte[] _packet = new byte[ReportSize];
    private readonly Timer _keepAliveTimer;

    private bool _hasSentFrame;
    private long _lastTxMs;
    private bool _disposed;

    public M87UpdateQueue(IDeviceUpdateTrigger updateTrigger, HidStream stream)
        : base(updateTrigger)
    {
        _stream = stream;
        _stream.ReadTimeout = 200;
        _stream.WriteTimeout = 200;

        TryWriteSimpleCommand(CmdModeEnable);
        _keepAliveTimer = new Timer(static state => ((M87UpdateQueue)state!).SendKeepAliveIfIdle(), this, KeepAliveIntervalMs, KeepAliveIntervalMs);
    }

    protected override bool Update(ReadOnlySpan<(object key, Color color)> dataSet)
    {
        lock (_txLock)
        {
            if (_disposed)
                return false;

            bool anyDirty = false;
            foreach ((object key, Color color) in dataSet)
            {
                if (key is not int index || (uint)index >= LedCount)
                    continue;

                byte r = (byte)Math.Clamp((int)MathF.Round(color.R * 255f), 0, 255);
                byte g = (byte)Math.Clamp((int)MathF.Round(color.G * 255f), 0, 255);
                byte b = (byte)Math.Clamp((int)MathF.Round(color.B * 255f), 0, 255);

                int offset = index * 3;
                if (!_hasSentFrame || _lastRgb[offset] != r || _lastRgb[offset + 1] != g || _lastRgb[offset + 2] != b)
                {
                    _lastRgb[offset] = r;
                    _lastRgb[offset + 1] = g;
                    _lastRgb[offset + 2] = b;
                    _dirty[index] = true;
                    anyDirty = true;
                }
            }

            if (anyDirty)
            {
                if (!FlushDirtyRanges())
                    return false;
                _hasSentFrame = true;
            }
            else if (Environment.TickCount64 - _lastTxMs >= KeepAliveIntervalMs)
            {
                if (!TryWriteSimpleCommand(CmdModeEnable))
                    return false;
            }

            return true;
        }
    }

    public override void Reset()
    {
        lock (_txLock)
        {
            _hasSentFrame = false;
            Array.Clear(_dirty);
        }

        base.Reset();
    }

    public override void Dispose()
    {
        lock (_txLock)
        {
            if (_disposed)
                return;
            _disposed = true;
            _keepAliveTimer.Dispose();
            TryWriteSimpleCommand(CmdModeDisable);
            _stream.Dispose();
        }

        base.Dispose();
        GC.SuppressFinalize(this);
    }

    private bool FlushDirtyRanges()
    {
        int i = 0;
        while (i < LedCount)
        {
            if (!_dirty[i])
            {
                i++;
                continue;
            }

            int start = i;
            int count = 0;
            while (i < LedCount && _dirty[i] && count < MaxLedsPerPacket)
            {
                _dirty[i] = false;
                count++;
                i++;
            }

            Array.Clear(_packet);
            _packet[0] = 0x00;
            _packet[1] = CmdStreamRgb;
            _packet[2] = (byte)start;
            _packet[3] = (byte)count;
            Array.Copy(_lastRgb, start * 3, _packet, 4, count * 3);

            if (!TryWritePacket())
                return false;
        }

        return true;
    }

    private void SendKeepAliveIfIdle()
    {
        lock (_txLock)
        {
            if (_disposed)
                return;
            if (Environment.TickCount64 - _lastTxMs >= KeepAliveIntervalMs)
                TryWriteSimpleCommand(CmdModeEnable);
        }
    }

    private bool TryWriteSimpleCommand(byte command)
    {
        Array.Clear(_packet);
        _packet[0] = 0x00;
        _packet[1] = command;
        return TryWritePacket();
    }

    private bool TryWritePacket()
    {
        try
        {
            _stream.Write(_packet, 0, ReportSize);
            _lastTxMs = Environment.TickCount64;
            return true;
        }
        catch (Exception ex) when (ex is IOException or TimeoutException or ObjectDisposedException)
        {
            return false;
        }
    }
}
