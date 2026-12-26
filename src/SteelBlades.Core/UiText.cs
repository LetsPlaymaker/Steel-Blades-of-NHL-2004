namespace SteelBlades.Core;

/// <summary>
/// The launcher's language (German or English). Messages that reach the player are written in
/// both; <see cref="T"/> picks the one for the current language.
/// </summary>
public static class UiText
{
    public static bool English { get; set; }

    public static string T(string german, string english) => English ? english : german;
}

/// <summary>
/// Files a release package brings next to SteelBlades.exe, in <c>files\</c>: the renderer
/// (<c>d3d8.dll</c>) and the announcer (<c>voice\voice1..4.wav</c>). A development checkout
/// uses its own build output instead (<c>work\build</c>).
/// </summary>
public static class AppFiles
{
    public static string Dir => Environment.GetEnvironmentVariable("STEELBLADES_FILES") is { Length: > 0 } test ? test : Path.Combine(AppContext.BaseDirectory, "files");
    public static string Renderer => Path.Combine(Dir, "d3d8.dll");
    public static string Voice(int id) => Path.Combine(Dir, "voice", $"voice{id}.wav");
}
