ESP-OS Tools installation

This setup installs the ESP-OS VS Code extension and Corpus Workbench together.
Microsoft Visual Studio Code must already be installed. Setup locates its
code.cmd command line tool, or accepts /CODECLI="the-full-path-to-code.cmd".
Corpus Workbench is installed silently before the VS Code extension, and either
component's failure makes this setup return a nonzero exit code.

No editor is automatically opened or reloaded. Reload VS Code when convenient
to activate an updated extension; running QEMU and serial sessions are untouched.

Corpus Workbench uses its standard per-user installation and includes its .NET
desktop runtime, native generator, tools and data. Its original six OpenNLP
collection profiles require a JDK 17 or newer as documented in its own README.

The setup-files uninstaller removes only this wrapper's files and registration.
It intentionally leaves the VS Code extension and shared Corpus Workbench
installed. Remove the extension through VS Code's Extensions view and remove
Corpus Workbench through its own per-user uninstaller when desired. User
settings, corpora and generated models are never reset.

If the extension installation fails after Workbench succeeds, Workbench remains
available. Correct the VS Code/network problem and rerun this setup to complete
the extension installation.
