#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Json.h"

namespace Agentur::Core
{
    /// Installed from the Store, the package's own LocalState; empty when not
    /// packaged. Windows would redirect writes to plain %LOCALAPPDATA%.
    std::wstring PackageLocalState();

    /// The folder AGENTUR_DATA names, for the store and settings both, so a
    /// test or a probe can run beside the user's own Agentur; or empty.
    std::wstring DataOverride();

    /// Persisted preferences, as JSON in settings.json. Projects and
    /// conversations live in the store (DESIGN.md section 7), and the
    /// optional API key in Credential Manager - never in this file.
    ///
    /// Loading is deliberately forgiving: a corrupt or unreadable file yields
    /// defaults, because an app that refuses to start over a bad settings
    /// file is worse than one that forgets a preference.
    struct AppSettings
    {
        /// The model new conversations start with, and how much effort; an
        /// empty effort is the model's own.
        struct ModelChoice
        {
            std::wstring Model;
            std::wstring Effort;
            bool operator==(ModelChoice const&) const = default;
        };

        /// What a conversation asks about (Agents::Mode) when it starts and
        /// when it is taken up again; empty: as before, which is the agent's
        /// default for a new one and as it was left for another.
        struct ModeChoice
        {
            std::wstring New;
            std::wstring Continued;
            bool operator==(ModeChoice const&) const = default;
        };

        /// What there is to choose from, in percent.
        static constexpr int TextSizes[]{ 70, 80, 90, 100, 110, 120, 130, 140, 150, 175, 200 };

        /// How many conversations may work at once; others wait their turn.
        int MaxWorking{ 4 };
        /// How long an agent's process is kept after its last turn.
        int IdleMinutes{ 15 };
        /// The left side's width as the user dragged it, in DIPs.
        int NavPaneWidth{ 300 };
        /// Of Changes beside the chats, as the user dragged it; 0: a share of the window.
        int ChangesWidth{ 0 };
        /// The left side is only a row of icons, and the chat has the window.
        bool NavCollapsed{ false };
        /// The conversation last on show, to begin with next time.
        std::wstring LastShown;
        /// Those pinned to the board, in order.
        std::vector<std::wstring> Board;
        /// The spot among them of the chat that shows what is chosen on the
        /// left; -1: after them all.
        int BoardFree{ -1 };
        /// Of all text in the app, in percent of what Windows has.
        int TextSize{ 100 };
        /// The .theme file whose look Agentur has, or empty: what Windows has.
        std::wstring Theme;
        /// Commands show what they are and printed, without being opened.
        bool ShowCommands{ true };
        /// Notifications: when an agent needs the user, and when one is done.
        bool NotifyNeedsYou{ true }, NotifyDone{ false };
        /// The PC does not go to sleep by itself while an agent works.
        bool KeepAwake{ false };
        /// Agentur updates Claude Code (Conversations::UpdateTools).
        bool UpdateAgents{ true };
        /// The CPU's temperature in the title bar, which takes the program Core Temp.
        bool ShowHeat{ false };
        /// The quick window's: "Ctrl+Alt+Space", or empty for none.
        std::wstring QuickShortcut;
        /// The user has been told what being reached from the phone means.
        bool PhoneExplained{ false };
        /// Where the user has said that agents may start (DESIGN.md section
        /// 10). A folder inside one is trusted with it.
        std::vector<std::wstring> TrustedFolders;

        /// Where conversations were last started, the latest first.
        std::vector<std::wstring> RecentFolders;
        /// Where the user has said that an agent's program is, by the agent.
        std::map<std::wstring, std::wstring> Programs;
        /// By the agent. One that is not here starts with what was last used in
        /// the project.
        std::map<std::wstring, ModelChoice> Models;
        /// What Commit and Sync in Changes run Claude Code with (DESIGN.md
        /// section 11). No model: ChoreDefault. No effort: the model's own.
        ModelChoice ChoreModel;
        static ModelChoice ChoreDefault() { return { L"sonnet", L"low" }; }
        ModelChoice Chore() const { return ChoreModel.Model.empty() ? ChoreDefault() : ChoreModel; }
        /// By the agent; one that is not here has neither chosen.
        std::map<std::wstring, ModeChoice> Modes;
        /// The agent last started with, by its id.
        std::wstring LastAgent;
        static constexpr size_t MostRecentFolders = 8;

        /// Puts the folder first among the recent ones.
        void Used(std::wstring const& folder);
        bool Trusts(std::wstring_view folder) const;

        static constexpr int MinWorking = 1, MostWorking = 16;
        static constexpr int MinIdleMinutes = 1, MostIdleMinutes = 24 * 60;
        static constexpr int MinCpuLimit = 10;
        /// A project's: 0 for what is no limit, and otherwise one that can be worked with.
        static int CpuLimitOf(int percent) { return percent <= 0 || percent >= 100 ? 0 : percent < MinCpuLimit ? MinCpuLimit : percent; }

        static std::wstring DefaultDirectory();
        static std::wstring DefaultPath();
        /// Agentur's own copies of pictures, until they are sent.
        static std::wstring AttachmentsDirectory();

        static AppSettings LoadDefault();
        static AppSettings Load(std::wstring const& path);

        /// Writes via a temporary file, so a crash mid-save cannot truncate
        /// the settings. Returns false if nothing could be written.
        bool Save(std::optional<std::wstring> const& path = std::nullopt) const;

        static AppSettings FromJson(Json::Value const& root);
        Json::Value ToJson() const;

        bool operator==(AppSettings const&) const = default;
    };
}
