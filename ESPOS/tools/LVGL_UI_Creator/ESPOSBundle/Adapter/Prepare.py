"""Generate small ESP-OS consumer hooks from the current upstream editor source."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile


FILES = {
    'UICreator/main.cpp': 'main.cpp',
    'UICreator/Windows/UI.cpp': 'UI.cpp',
    'UICreator/Windows/Menus.cpp': 'Menus.cpp',
}


def replace_once(text, anchor, replacement, name):
    if text.count(anchor) != 1:
        raise ValueError('Unsupported upstream editor integration point in ' + name +
                         ': expected exactly one ' + repr(anchor[:95]))
    return text.replace(anchor, replacement, 1)


def main_source(text):
    name = 'UICreator/main.cpp'
    text = replace_once(text, '#include <filesystem>\n',
                        '#include <filesystem>\n#include <ESPOSEditor.h>\n', name)
    text = replace_once(
        text,
        '    bool smoke=false, languageModels=false, themeGallery=false, runScreen=false, piLinux=false;std::string initialProject;\n',
        '    bool smoke=false, languageModels=false, themeGallery=false, runScreen=false, piLinux=false, esposSend=false;\n'
        '    std::string initialProject, esposFormat="c";std::filesystem::path esposProject;\n', name)
    anchor = '        else if(argument.rfind("--",0)!=0)initialProject=argument;\n'
    text = replace_once(text, anchor, r'''        else if(argument=="--espos-project") {
            if(++index>=argc){fprintf(stderr,"Missing directory for --espos-project\n");return EXIT_FAILURE;}
            esposProject=std::filesystem::u8path(argv[index]);
        }
        else if(argument=="--espos-send-and-exit")esposSend=true;
        else if(argument=="--espos-format") {
            if(++index>=argc){fprintf(stderr,"Missing c or protobuf for --espos-format\n");return EXIT_FAILURE;}
            esposFormat=argv[index];
            if(esposFormat!="c"&&esposFormat!="protobuf"){fprintf(stderr,"ESP-OS output must be c or protobuf\n");return EXIT_FAILURE;}
        }
''' + anchor, name)
    anchor = '''    if (interactive)
    {
        uiWindow.EnableSessionPersistence();
    }
'''
    text = replace_once(text, anchor, r'''    if(esposSend && (esposProject.empty() || initialProject.empty())) {
        fprintf(stderr,"Usage: UICreator --espos-project DIRECTORY --espos-format c|protobuf --espos-send-and-exit DESIGN.json\n");
        return EXIT_FAILURE;
    }
    if(!esposProject.empty()) {
        try {ESPOSEditor::SetProject(esposProject,esposFormat);}
        catch(const std::exception& error){fprintf(stderr,"%s\n",error.what());return EXIT_FAILURE;}
    }
    if(interactive && !esposSend) {
        if(ESPOSEditor::Project().empty())uiWindow.EnableSessionPersistence();
        else uiWindow.EnableSessionPersistence(ESPOSEditor::Project()/".creator/ui/editor-session");
    }
''', name)
    anchor = '''    if(!initialProject.empty()) {
        uiWindow.MenuAction("recent:"+initialProject);
        uiWindow.MenuAction("fit-canvas");
    } else if(interactive && !lv_obj_get_child_count(lv_layer_top()))uiWindow.MenuAction("welcome");
'''
    text = replace_once(text, anchor, r'''    if(!initialProject.empty()) {
        if(esposSend) {
            try {uiWindow.ApplyDocument(ESPOSEditor::LoadDocument(std::filesystem::u8path(initialProject)));}
            catch(const std::exception& error){fprintf(stderr,"%s\n",error.what());return EXIT_FAILURE;}
        } else uiWindow.MenuAction("recent:"+initialProject);
        uiWindow.MenuAction("fit-canvas");
    } else if(interactive && !esposSend && !lv_obj_get_child_count(lv_layer_top()))uiWindow.MenuAction("welcome");
    if(esposSend) {
        try {
            const auto path=ESPOSEditor::Send(uiWindow.ProjectDocument(),
                std::filesystem::absolute(std::filesystem::u8path(initialProject)).parent_path());
            printf("UI sent to ESP-OS: %s\n",path.u8string().c_str());return EXIT_SUCCESS;
        } catch(const std::exception& error){fprintf(stderr,"%s\n",error.what());return EXIT_FAILURE;}
    }
''', name)
    return text


def ui_source(text):
    name = 'UICreator/Windows/UI.cpp'
    text = replace_once(text, '#include "UI.h"\n',
                        '#include "UI.h"\n#include <ESPOSEditor.h>\n', name)
    anchor = '    else if (action == "redo") Redo();\n'
    return replace_once(text, anchor, anchor + r'''    else if(action.rfind("espos-format:",0)==0) {
        try {
            ESPOSEditor::SetProject(ESPOSEditor::Project(),action.substr(13));
            sessionNotice="ESP-OS output: "+ESPOSEditor::Format();
        } catch(const std::exception& error){ProductWindows::Message("Cannot set ESP-OS output",error.what());}
    }
    else if(action=="espos-send") {
        try {
            FinishSelectionGesture();
            const auto path=ESPOSEditor::Send(ProjectDocument(),std::filesystem::u8path(projectPath).parent_path());
            sessionNotice="UI sent to ESP-OS: "+path.u8string();
            ProductWindows::Message("UI sent to ESP-OS","Generated UI and assets saved to\n"+path.u8string()+
                "\n\nReturn to ESP-OS Project Creator, regenerate changed settings if requested, then Build or Upload.");
        } catch(const std::exception& error){ProductWindows::Message("Could not send UI to ESP-OS",error.what());}
    }
''', name)


def menus_source(text):
    name = 'UICreator/Windows/Menus.cpp'
    text = replace_once(text, '#include "UI.h"\n',
                        '#include "UI.h"\n#include <ESPOSEditor.h>\n', name)
    anchor = '        add("Save project as...", "save-as", "Ctrl+Shift+S", !fileDialog);\n'
    text = replace_once(text, anchor, anchor + '''        separator(); add("Send UI to ESP-OS", "espos-send", "", canEdit && !ESPOSEditor::Project().empty());
        child("ESP-OS output format", "ESP-OS output format", canEdit && !ESPOSEditor::Project().empty());
''', name)
    anchor = '    } else if (name == "Recent projects") {\n'
    return replace_once(text, anchor, '''    } else if(name=="ESP-OS output format") {
        add(ESPOSEditor::Format()=="c"?"Compiled C (selected)":"Compiled C","espos-format:c");
        add(ESPOSEditor::Format()=="protobuf"?"Protobuf + libraries (selected)":"Protobuf + libraries","espos-format:protobuf");
''' + anchor, name)


def prepare(source, output):
    source = Path(source).resolve(strict=True)
    output = Path(output).resolve()
    if output == source or output.is_relative_to(source) or source.is_relative_to(output):
        raise ValueError('Generated editor adapter must stay outside the upstream source checkout')
    renderers = (main_source, ui_source, menus_source)
    generated = {}
    inputs = {}
    # Validate every insertion before writing any output. A new upstream layout
    # fails visibly without modifying the checkout or the last generated hooks.
    for (relative, name), render in zip(FILES.items(), renderers):
        path = source / relative
        if not path.is_file() or not path.resolve().is_relative_to(source):
            raise ValueError('Required upstream source is missing or redirected: ' + relative)
        original = path.read_bytes()
        inputs[relative] = hashlib.sha256(original).hexdigest()
        contents = render(original.decode('utf-8-sig').replace('\r\n', '\n'))
        generated[name] = ('// Generated ESP-OS integration; edit ESPOSBundle/Adapter, not this file.\n' +
                           contents).encode('utf-8')
    manifest = {'format': 1, 'inputs': inputs,
                'outputs': {name: hashlib.sha256(data).hexdigest()
                            for name, data in generated.items()}}
    generated['adapter-manifest.json'] = (json.dumps(manifest, indent=2) + '\n').encode('utf-8')
    output.mkdir(parents=True, exist_ok=True)
    for name, contents in generated.items():
        destination = output / name
        if destination.exists() and not destination.is_file():
            raise ValueError('Generated adapter destination is not a file: ' + str(destination))
        if destination.is_file() and destination.read_bytes() == contents:
            continue
        with tempfile.NamedTemporaryFile(dir=output, prefix='.adapter-', delete=False) as stream:
            temporary = Path(stream.name)
        try:
            temporary.write_bytes(contents)
            temporary.replace(destination)
        finally:
            temporary.unlink(missing_ok=True)
    return manifest


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    prepare(args.source, args.output)
    print('Prepared ESP-OS editor hooks at', args.output)
