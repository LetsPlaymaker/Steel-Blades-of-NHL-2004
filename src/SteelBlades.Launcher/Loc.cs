using System.ComponentModel;
using System.Globalization;
using System.Windows.Data;
using System.Windows.Markup;
using SteelBlades.Core;

namespace SteelBlades.Launcher;

/// <summary>
/// The launcher's language, German or English. The XAML texts follow it at once through
/// <see cref="T"/>; texts set from code are refilled by the window when it changes.
/// </summary>
public sealed class Loc : INotifyPropertyChanged
{
    public static Loc I { get; } = new();

    public event PropertyChangedEventHandler? PropertyChanged;

    public bool English
    {
        get => UiText.English;
        set
        {
            if (UiText.English == value) return;
            UiText.English = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(English)));
        }
    }

    /// <summary>"de" or "en" from the settings; empty: the system's language (German if it is German, else English).</summary>
    public static string Resolve(string? setting) =>
        setting is "de" or "en" ? setting : CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "de" ? "de" : "en";

    public static string L(string german, string english) => UiText.T(german, english);
}

/// <summary>A text in both languages: <c>{l:T De='Spielen', En='Play'}</c>.</summary>
[MarkupExtensionReturnType(typeof(object))]
public sealed class T : MarkupExtension
{
    public string De { get; set; } = "";
    public string En { get; set; } = "";

    public override object ProvideValue(IServiceProvider serviceProvider) =>
        new Binding(nameof(Loc.English)) { Source = Loc.I, Mode = BindingMode.OneWay, Converter = new Pick(De, En) }.ProvideValue(serviceProvider);

    private sealed class Pick(string de, string en) : IValueConverter
    {
        public object Convert(object value, Type targetType, object parameter, CultureInfo culture) => value is true ? en : de;
        public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => throw new NotSupportedException();
    }
}
