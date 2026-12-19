using System.Diagnostics;
var folder=Path.GetFullPath(Path.Combine(AppContext.BaseDirectory,"..","revision18-x64"));
var argumentsFile=Path.Combine(AppContext.BaseDirectory,"arguments.txt");
var arguments=File.Exists(argumentsFile)?File.ReadAllText(argumentsFile):"--manual --settings";
Process.Start(new ProcessStartInfo(Path.Combine(folder,"TouchToys.exe"),arguments){WorkingDirectory=folder,UseShellExecute=true});
