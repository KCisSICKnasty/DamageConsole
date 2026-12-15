using System;
using System.Collections.Generic;
using System.IO;
using PCompiler;

class Compile {
    static int Main(string[] args) {
        AppDomain.CurrentDomain.AssemblyResolve += (sender, e) => {
            var file = Path.Combine(args[0], new System.Reflection.AssemblyName(e.Name).Name + ".dll");
            return File.Exists(file) ? System.Reflection.Assembly.LoadFrom(file) : null;
        };
        try {
            return Run(args);
        } catch (Exception problem) {
            Console.Error.WriteLine(problem);
            return 1;
        }
    }

    static int Run(string[] args) {
        var compiler = new Compiler();
        compiler.CompilerErrorHandler += (sender, e) =>
            Console.Error.WriteLine("{0}({1},{2}): {3}", e.Filename, e.LineNumber, e.ColumnNumber, e.Message);
        compiler.eAsmOption = Compiler.AssemblyOption.GenerateOnly;
        compiler.OutputFolder = Environment.CurrentDirectory;
        compiler.ImportFolders = new List<string>(args[1].Split(';'));
        string script = args[2];
        compiler.SetPathForObject(script, Path.GetFullPath(script + ".psc"));
        return compiler.Compile(script, "Institute_Papyrus_Flags.flg", false, false, true) ? 0 : 1;
    }
}
