#pragma once

#include <functional>
#include <string>
#include "Json.h"
#include "Native/Editor.h"
#include "Repositories.h"

/// A file that is clicked in a page opens over it, in the viewer that the Git
/// view has (DESIGN.md section 8), and not in another program. Every page has
/// blocks.js, which draws it.
namespace Agentur::FileView
{
    /// The texts the viewer needs, besides those of the page.
    inline constexpr wchar_t const* Texts[]{ L"Close", L"GitOpenFile" };

    /// place: a path, whole or from folder, and maybe ":12" after it. The page
    /// is sent { type: "opened", path, editor, line?, blocks }, editor being
    /// what it sends back as { type: "edit", path } for the button that opens
    /// it in the editor. False when there is no such file.
    inline bool Open(Repositories& git, std::wstring const& place, std::wstring const& folder, std::function<void(Core::Json::Value const&)> post)
    {
        std::wstring line;
        auto path = Native::Editor::Find(place, folder, line);
        if (path.empty()) return false;
        git.Whole(folder, path, [post = std::move(post), path, line](Core::Json::Value const& blocks)
        {
            auto told = Core::Json::Value::MakeObject();
            told.Set(L"type", L"opened");
            told.Set(L"path", path);
            told.Set(L"editor", line.empty() ? path : path + L":" + line);
            if (!line.empty()) told.Set(L"line", _wtoi(line.c_str()));
            told.Set(L"blocks", blocks);
            post(told);
        });
        return true;
    }

    /// What the page sends back for the button: the whole path it was given.
    /// The editor only shows a file; it never runs one.
    inline void Edit(std::wstring const& editor)
    {
        if (editor.size() > 2 && editor[1] == L':') Native::Editor::Open(editor, {});
    }
}
