using Artemis.Core;
using Artemis.Core.DeviceProviders;
using Artemis.Core.Services;
using RGB.NET.Core;
using Serilog;

namespace Artemis.Plugins.Devices.AttackSharkM87;

[PluginFeature(Name = "AttackShark M87 Device Provider")]
public class AttackSharkM87Plugin : DeviceProvider
{
    private readonly IDeviceService _deviceService;
    private readonly ILogger _logger;
    private M87RgbDeviceProvider? _deviceProvider;

    public AttackSharkM87Plugin(IDeviceService deviceService, ILogger logger)
    {
        _deviceService = deviceService;
        _logger = logger;

        CanDetectPhysicalLayout = true;
        CanDetectLogicalLayout = false;
        CreateMissingLedsSupported = false;
        RemoveExcessiveLedsSupported = false;
    }

    public override IRGBDeviceProvider RgbDeviceProvider => _deviceProvider ??= new M87RgbDeviceProvider();

    public override void Enable()
    {
        _logger.Debug("Enabling AttackShark M87 direct USB HID device provider");
        _deviceService.AddDeviceProvider(this);
    }

    public override void Disable()
    {
        _logger.Debug("Disabling AttackShark M87 direct USB HID device provider");
        _deviceService.RemoveDeviceProvider(this);
        _deviceProvider?.Dispose();
        _deviceProvider = null;
    }
}
