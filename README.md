# AM Asset Catalog

Find the right model, drawing or cut file for your next project. AM keeps your
3D printing, CNC and laser cutting files in a local library. Each asset is a ZIP
with its files, notes and source information. AM can rebuild the search index
from those ZIPs.

![The AM library with model cards and a preview of the selected asset](docs/user/images/catalog.png)

## What you can do

- Import folders, ZIP, RAR and 7z archives. Review the plan and check for duplicates before you import.
- Browse pictures, rotate STL, 3MF, OBJ and PLY models and check their dimensions.
- Open a file in your slicer or editor, then bring the edit back into the asset.
- Find assets by name, tag or format. Save searches, mark assets for attention and edit several together.
- Export a whole asset or selected files. Back up a library and restore it to a new folder.

[View an STL model](docs/user/images/model.png) · [Review an import](docs/user/images/import.png)

## Download and run

Download **am-0.1.0-beta.2-windows-x64.zip** from [Releases](https://github.com/Y2Kill/3D_am/releases).

Extract the entire ZIP and open **am-gui.exe**. No installation is needed.
Keep the other files and folders beside the program.

> **Use the beta at your own risk.** AM is provided as is, without warranty. Errors can
> damage or delete data, and the authors are not liable for any loss
> ([license](LICENSE), sections 15 and 16). Importing copies your files and leaves the
> originals in place. Keep those originals and [back up your library](docs/user/gui/backup.md) regularly.

## Try one model

1. Choose **New Library…**. Enter a name and a new or empty folder on a fixed local NTFS drive. Choose **Create Library**.
2. Drag an STL file from outside the library into the window. Choose **Scan Sources**.
3. Review **Contents**. If the file is ready, choose **Import 1 Asset**, then **Show Imported** when the job finishes.
4. Press **Ctrl+F**, type part of the file name and press **Enter**.

Follow the [Quick start](docs/user/gui/quick-start.md) to save a search.
Press **F1** for offline help or read the [User Guide](docs/user/gui/index.md)
and [command-line reference](docs/user/cli.md).

## Beta limits

- The beta is for **Windows 10 (1809 or later) and Windows 11, x64**.
- Make a fresh backup before large imports or bulk edits.
- This version upgrades each library when you first open it for writing. After that, 0.1.0-beta.1 can no longer search or change that library.
- The download is unsigned. Windows may show **Windows protected your PC** or list the publisher as unknown. If you are unsure where the file came from, cancel.
- The 3D viewer opens STL, 3MF, OBJ and PLY, without colors, materials or textures. It needs OpenGL 3.3.
- AM works offline. It opens a browser only when you choose an external link or a feedback command.

## Feedback

[Report a bug](https://github.com/Y2Kill/3D_am/issues/new?template=bug.yml),
[suggest a feature](https://github.com/Y2Kill/3D_am/issues/new?template=feature.yml)
or [ask a question](https://github.com/Y2Kill/3D_am/discussions).
**Help → Copy Report Template** gives you a template without a GitHub account. Public attachments are visible to everyone.

## License

AM is free software under the [GNU General Public License, version 3](LICENSE). It comes with no warranty.
An [additional permission](LICENSE-EXCEPTION) lets you distribute it together with the 7-Zip library, which reads RAR and 7z.
The [schemas](schemas/LICENSE), the [plugin SDK](sdk/LICENSE) and the [golden ZIP corpus](tests/fixtures/golden/LICENSE)
are under the Apache License 2.0 instead, so that other programs can support the asset format.
Third-party components keep their own licenses.

[Developer guide](docs/developer/README.md) · [Changelog](CHANGELOG.md)
