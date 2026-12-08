using HidSharp;
using RGB.NET.Core;

namespace Artemis.Plugins.Devices.AttackSharkM87;

/// <summary>
/// RGB.NET device provider that discovers the AttackShark M87 directly on USB Raw HID (0x0C45:0x8006, Usage Page 0xFF60).
/// </summary>
public sealed class M87RgbDeviceProvider : AbstractRGBDeviceProvider
{
    private const int VendorId = 0x0C45;
    private const int ProductId = 0x8006;
    private const int RawReportLength = 33;
    private const byte CmdGetUniqueId = 0x23;

    public M87RgbDeviceProvider()
        : base(1.0 / 60.0)
    {
    }

    protected override void InitializeSDK()
    {
    }

    protected override IEnumerable<IRGBDevice> LoadDevices()
    {
        foreach (HidDevice hidDevice in DeviceList.Local.GetHidDevices(VendorId, ProductId))
        {
            if (hidDevice.GetMaxInputReportLength() != RawReportLength ||
                hidDevice.GetMaxOutputReportLength() != RawReportLength)
            {
                continue;
            }

            if (!hidDevice.TryOpen(out HidStream? stream))
                continue;

            if (!VerifyM87Handshake(stream))
            {
                stream.Dispose();
                continue;
            }

            IDeviceUpdateTrigger updateTrigger = GetUpdateTrigger();
            M87UpdateQueue updateQueue = new(updateTrigger, stream);
            yield return new M87KeyboardDevice(updateQueue);
            yield break;
        }
    }

    protected override void Reset()
    {
        foreach (IRGBDevice device in InternalDevices)
            device.Dispose();

        base.Reset();
    }

    private static bool VerifyM87Handshake(HidStream stream)
    {
        try
        {
            stream.ReadTimeout = 200;
            stream.WriteTimeout = 200;

            byte[] outReport = new byte[RawReportLength];
            outReport[0] = 0x00;
            outReport[1] = CmdGetUniqueId;
            stream.Write(outReport, 0, RawReportLength);

            byte[] inReport = new byte[RawReportLength];
            int read = stream.Read(inReport, 0, RawReportLength);
            return read >= 5
                && inReport[1] == CmdGetUniqueId
                && inReport[2] == 0x4D
                && inReport[3] == 0x87
                && inReport[4] == 0x01;
        }
        catch (Exception ex) when (ex is IOException or TimeoutException or ObjectDisposedException)
        {
            return false;
        }
    }
}
