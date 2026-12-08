using RGB.NET.Core;

namespace Artemis.Plugins.Devices.AttackSharkM87;

public sealed class M87KeyboardDeviceInfo : IKeyboardDeviceInfo
{
    public RGBDeviceType DeviceType => RGBDeviceType.Keyboard;
    public string DeviceName => "AttackShark M87";
    public string Manufacturer => "AttackShark";
    public string Model => "M87 QMK";
    public object? LayoutMetadata { get; set; }
    public KeyboardLayoutType Layout => KeyboardLayoutType.ANSI;
}

/// <summary>
/// Physical 92-LED layout for the AttackShark M87 (87 ANSI TKL keys + mode indicator + logo + right light strip).
/// </summary>
public sealed class M87KeyboardDevice : AbstractRGBDevice<IKeyboardDeviceInfo>, IKeyboard
{
    private const double KeyUnit = 19.0;

    private static readonly (int Index, LedId Id, double X, double Y, double W)[] LedLayout =
    [
        // Row 0: Esc, F1..F12, PrtSc, ScrLk, Pause (LEDs 0..15)
        (0, LedId.Keyboard_Escape, 0, 0, 1),
        (1, LedId.Keyboard_F1, 2, 0, 1),
        (2, LedId.Keyboard_F2, 3, 0, 1),
        (3, LedId.Keyboard_F3, 4, 0, 1),
        (4, LedId.Keyboard_F4, 5, 0, 1),
        (5, LedId.Keyboard_F5, 6.5, 0, 1),
        (6, LedId.Keyboard_F6, 7.5, 0, 1),
        (7, LedId.Keyboard_F7, 8.5, 0, 1),
        (8, LedId.Keyboard_F8, 9.5, 0, 1),
        (9, LedId.Keyboard_F9, 11, 0, 1),
        (10, LedId.Keyboard_F10, 12, 0, 1),
        (11, LedId.Keyboard_F11, 13, 0, 1),
        (12, LedId.Keyboard_F12, 14, 0, 1),
        (13, LedId.Keyboard_PrintScreen, 15.25, 0, 1),
        (14, LedId.Keyboard_ScrollLock, 16.25, 0, 1),
        (15, LedId.Keyboard_PauseBreak, 17.25, 0, 1),

        // Row 1: Number row + Ins/Home/PgUp (LEDs 16..32)
        (16, LedId.Keyboard_GraveAccentAndTilde, 0, 1.25, 1),
        (17, LedId.Keyboard_1, 1, 1.25, 1),
        (18, LedId.Keyboard_2, 2, 1.25, 1),
        (19, LedId.Keyboard_3, 3, 1.25, 1),
        (20, LedId.Keyboard_4, 4, 1.25, 1),
        (21, LedId.Keyboard_5, 5, 1.25, 1),
        (22, LedId.Keyboard_6, 6, 1.25, 1),
        (23, LedId.Keyboard_7, 7, 1.25, 1),
        (24, LedId.Keyboard_8, 8, 1.25, 1),
        (25, LedId.Keyboard_9, 9, 1.25, 1),
        (26, LedId.Keyboard_0, 10, 1.25, 1),
        (27, LedId.Keyboard_MinusAndUnderscore, 11, 1.25, 1),
        (28, LedId.Keyboard_EqualsAndPlus, 12, 1.25, 1),
        (29, LedId.Keyboard_Backspace, 13, 1.25, 2),
        (30, LedId.Keyboard_Insert, 15.25, 1.25, 1),
        (31, LedId.Keyboard_Home, 16.25, 1.25, 1),
        (32, LedId.Keyboard_PageUp, 17.25, 1.25, 1),

        // Row 2: Tab..Backslash + Del/End/PgDn (LEDs 33..49)
        (33, LedId.Keyboard_Tab, 0, 2.25, 1.5),
        (34, LedId.Keyboard_Q, 1.5, 2.25, 1),
        (35, LedId.Keyboard_W, 2.5, 2.25, 1),
        (36, LedId.Keyboard_E, 3.5, 2.25, 1),
        (37, LedId.Keyboard_R, 4.5, 2.25, 1),
        (38, LedId.Keyboard_T, 5.5, 2.25, 1),
        (39, LedId.Keyboard_Y, 6.5, 2.25, 1),
        (40, LedId.Keyboard_U, 7.5, 2.25, 1),
        (41, LedId.Keyboard_I, 8.5, 2.25, 1),
        (42, LedId.Keyboard_O, 9.5, 2.25, 1),
        (43, LedId.Keyboard_P, 10.5, 2.25, 1),
        (44, LedId.Keyboard_BracketLeft, 11.5, 2.25, 1),
        (45, LedId.Keyboard_BracketRight, 12.5, 2.25, 1),
        (46, LedId.Keyboard_Backslash, 13.5, 2.25, 1.5),
        (47, LedId.Keyboard_Delete, 15.25, 2.25, 1),
        (48, LedId.Keyboard_End, 16.25, 2.25, 1),
        (49, LedId.Keyboard_PageDown, 17.25, 2.25, 1),

        // Row 3: Caps..Enter (LEDs 50..62)
        (50, LedId.Keyboard_CapsLock, 0, 3.25, 1.75),
        (51, LedId.Keyboard_A, 1.75, 3.25, 1),
        (52, LedId.Keyboard_S, 2.75, 3.25, 1),
        (53, LedId.Keyboard_D, 3.75, 3.25, 1),
        (54, LedId.Keyboard_F, 4.75, 3.25, 1),
        (55, LedId.Keyboard_G, 5.75, 3.25, 1),
        (56, LedId.Keyboard_H, 6.75, 3.25, 1),
        (57, LedId.Keyboard_J, 7.75, 3.25, 1),
        (58, LedId.Keyboard_K, 8.75, 3.25, 1),
        (59, LedId.Keyboard_L, 9.75, 3.25, 1),
        (60, LedId.Keyboard_SemicolonAndColon, 10.75, 3.25, 1),
        (61, LedId.Keyboard_ApostropheAndDoubleQuote, 11.75, 3.25, 1),
        (62, LedId.Keyboard_Enter, 12.75, 3.25, 2.25),

        // Row 4: LShift..RShift + Up (LEDs 63..75)
        (63, LedId.Keyboard_LeftShift, 0, 4.25, 2.25),
        (64, LedId.Keyboard_Z, 2.25, 4.25, 1),
        (65, LedId.Keyboard_X, 3.25, 4.25, 1),
        (66, LedId.Keyboard_C, 4.25, 4.25, 1),
        (67, LedId.Keyboard_V, 5.25, 4.25, 1),
        (68, LedId.Keyboard_B, 6.25, 4.25, 1),
        (69, LedId.Keyboard_N, 7.25, 4.25, 1),
        (70, LedId.Keyboard_M, 8.25, 4.25, 1),
        (71, LedId.Keyboard_CommaAndLessThan, 9.25, 4.25, 1),
        (72, LedId.Keyboard_PeriodAndBiggerThan, 10.25, 4.25, 1),
        (73, LedId.Keyboard_SlashAndQuestionMark, 11.25, 4.25, 1),
        (74, LedId.Keyboard_RightShift, 12.25, 4.25, 2.75),
        (75, LedId.Keyboard_ArrowUp, 16.25, 4.25, 1),

        // Row 5: Bottom modifiers + Space + Left/Down/Right (LEDs 76..86)
        (76, LedId.Keyboard_LeftCtrl, 0, 5.25, 1.25),
        (77, LedId.Keyboard_LeftGui, 1.25, 5.25, 1.25),
        (78, LedId.Keyboard_LeftAlt, 2.5, 5.25, 1.25),
        (79, LedId.Keyboard_Space, 3.75, 5.25, 6.25),
        (80, LedId.Keyboard_RightAlt, 10, 5.25, 1.25),
        (81, LedId.Keyboard_Function, 11.25, 5.25, 1.25),
        (82, LedId.Keyboard_Application, 12.5, 5.25, 1.25),
        (83, LedId.Keyboard_RightCtrl, 13.75, 5.25, 1.25),
        (84, LedId.Keyboard_ArrowLeft, 15.25, 5.25, 1),
        (85, LedId.Keyboard_ArrowDown, 16.25, 5.25, 1),
        (86, LedId.Keyboard_ArrowRight, 17.25, 5.25, 1),

        // Indicators, logo, and right light strip (LEDs 87..91)
        (87, LedId.Keyboard_Custom1, 15.25, 4.25, 1), // M87 mode LED
        (88, LedId.LedStripe1, 17.25, 3.25, 1),       // Right strip top
        (89, LedId.LedStripe2, 17.25, 4.25, 1),       // Right strip bottom
        (90, LedId.Logo, 15.25, 3.25, 1),             // Logo left
        (91, LedId.LedStripe3, 16.25, 3.25, 1),       // Logo right
    ];

    public M87KeyboardDevice(M87UpdateQueue updateQueue)
        : base(new M87KeyboardDeviceInfo(), updateQueue)
    {
        foreach ((int index, LedId id, double x, double y, double w) in LedLayout)
            AddLed(id, new Point((float)(x * KeyUnit), (float)(y * KeyUnit)), new Size((float)(w * KeyUnit), (float)KeyUnit), index);
    }
}
