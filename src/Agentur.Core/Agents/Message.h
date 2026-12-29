#pragma once

#include <string>
#include <string_view>
#include <vector>
#include "Json.h"

/// What the user sends: words, and the pictures and files that go with them
/// (DESIGN.md section 8).
namespace Agentur::Core::Agents
{
    struct Attached
    {
        std::wstring Name;
        std::wstring Path;
        bool Picture{ false };
        /// A picture's own, once it is about to be sent: "image/png", and it
        /// as base64.
        std::wstring Media, Data;
        bool operator==(Attached const&) const = default;

        /// Reads the picture. False when it is none that agents take, or is
        /// not there: then it is only a file.
        bool Load();
    };

    struct Message
    {
        Message() = default;
        Message(std::wstring text) : Text(std::move(text)) {}
        Message(wchar_t const* text) : Text(text) {}

        /// While it waits; empty otherwise.
        std::wstring Id;
        std::wstring Text;
        std::vector<Attached> Files;
        bool operator==(Message const&) const = default;

        bool Empty() const { return Text.empty() && Files.empty(); }

        /// Without what the pictures hold.
        Json::Value ToJson() const;
        static Message FromJson(Json::Value const& value);
        static Json::Value ToJson(std::vector<Attached> const& files);
        static std::vector<Attached> FilesIn(Json::Value const* files);
    };

    /// Those that waited for the turn to end, as one: the words one after
    /// the other, with an empty line between them, and all the files. The
    /// first one's id. None: an empty one.
    Message Together(std::vector<Message> messages);

    /// The words with the files under them, as Claude Code takes files:
    /// @"C:\a b.txt", each on a line of its own.
    std::wstring WithFiles(Message const& message);
    /// The other way: takes them off the end of the text. Copilot's
    /// "[Resource link: file:///C:/a%20b.txt]" too.
    std::vector<Attached> TakeFiles(std::wstring& text);

    /// "file:///C:/a%20b.txt"
    std::wstring FileUri(std::wstring_view path);

    std::wstring Base64(std::string_view bytes);
    /// "image/png" by how the file begins, or empty when it is no picture
    /// that agents take.
    std::wstring PictureKind(std::string_view bytes);
}
