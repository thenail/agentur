#include "pch.h"
#include "Store/Store.h"
#include "Chat/Shorten.h"
#include "Chat/Words.h"
#include "Instructions.h"
#include <algorithm>
#include "Settings.h"
#include "sqlite3.h"
#include <ShlObj.h>

namespace Agentur::Core::Store
{
    using Json::Value;

    namespace
    {
        constexpr int Version = 14;

        [[noreturn]] void Fail(sqlite3* db, wchar_t const* what)
        {
            throw StoreError{ std::wstring(what) + L": " + Json::FromUtf8(sqlite3_errmsg(db)) };
        }

        void Execute(sqlite3* db, char const* sql)
        {
            if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK) Fail(db, L"store");
        }

        /// A prepared statement, finalized when it goes out of scope.
        class Statement
        {
        public:
            Statement(sqlite3* db, std::string const& sql) : m_db(db)
            {
                if (sqlite3_prepare_v2(db, sql.c_str(), -1, &m_statement, nullptr) != SQLITE_OK) Fail(db, L"prepare");
            }
            ~Statement() { sqlite3_finalize(m_statement); }
            Statement(Statement const&) = delete;
            Statement& operator=(Statement const&) = delete;

            /// Binds in order.
            Statement& operator<<(long long value) { sqlite3_bind_int64(m_statement, ++m_bound, value); return *this; }
            Statement& operator<<(int value) { return *this << static_cast<long long>(value); }
            Statement& operator<<(bool value) { return *this << static_cast<long long>(value); }
            Statement& operator<<(double value) { sqlite3_bind_double(m_statement, ++m_bound, value); return *this; }
            Statement& operator<<(std::string const& value)
            {
                sqlite3_bind_text(m_statement, ++m_bound, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
                return *this;
            }
            Statement& operator<<(std::wstring const& value) { return *this << Json::ToUtf8(value); }

            bool Step()
            {
                m_read = -1;
                int result = sqlite3_step(m_statement);
                if (result == SQLITE_ROW) return true;
                if (result != SQLITE_DONE) Fail(m_db, L"step");
                return false;
            }
            void Run()
            {
                while (Step()) {}
                sqlite3_reset(m_statement);
                sqlite3_clear_bindings(m_statement);
                m_bound = 0;
            }

            /// Reads the columns in order.
            long long Int() { return sqlite3_column_int64(m_statement, ++m_read); }
            bool Bool() { return Int() != 0; }
            double Real() { return sqlite3_column_double(m_statement, ++m_read); }
            std::wstring Text()
            {
                auto text = reinterpret_cast<char const*>(sqlite3_column_text(m_statement, ++m_read));
                return text ? Json::FromUtf8(std::string_view(text, static_cast<size_t>(sqlite3_column_bytes(m_statement, m_read)))) : std::wstring();
            }

        private:
            sqlite3* m_db;
            sqlite3_stmt* m_statement{};
            int m_bound{ 0 };
            int m_read{ -1 };
        };

        std::string Packed(Chat::Item const& item)
        {
            return Json::ToUtf8(Json::WriteCompact(Chat::IsTooLong(item) ? Chat::Shortened(item).ToJson() : item.ToJson()));
        }

        Chat::Answered AnsweredFrom(Statement& s)
        {
            Chat::Answered one;
            one.Number = s.Int();
            one.Conversation = s.Text();
            one.Time = s.Real();
            one.Tool = s.Text();
            one.Input = Json::Parse(s.Text()).value_or(Json::Value());
            one.Answer = s.Text();
            return one;
        }

        constexpr char ConversationColumns[] =
            "id, project, folder, session, title, renamed, model, effort, mode, created, used, pinned, hidden, unread, failed, ran, "
            "context, file, file_size, file_time, history, history_to, read_to, agent";
    }

    std::wstring Store::DefaultPath() { return AppSettings::DefaultDirectory() + L"\\agentur.db"; }

    Store::Store(std::wstring const& path)
    {
        SHCreateDirectoryExW(nullptr, path.substr(0, path.find_last_of(L'\\')).c_str(), nullptr);
        if (sqlite3_open_v2(Json::ToUtf8(path).c_str(), &m_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
        {
            StoreError error{ L"open: " + Json::FromUtf8(sqlite3_errmsg(m_db)) };
            sqlite3_close(m_db);
            throw error;
        }
        try
        {
            // The index is written from a thread of its own.
            sqlite3_busy_timeout(m_db, 5000);
            Execute(m_db, "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL; PRAGMA foreign_keys = ON;");
            Migrate();
        }
        catch (...)
        {
            sqlite3_close(m_db);
            throw;
        }
    }

    Store::~Store() { sqlite3_close(m_db); }

    void Store::Migrate()
    {
        long long version = 0;
        {
            Statement s(m_db, "PRAGMA user_version");
            if (s.Step()) version = s.Int();
        }
        if (version > Version) throw StoreError{ L"written by a newer Agentur" };
        if (version == Version) return;
        Together([&]
        {
            if (version < 1) Execute(m_db, R"(
                CREATE TABLE project (id INTEGER PRIMARY KEY, folder TEXT NOT NULL UNIQUE COLLATE NOCASE, position INTEGER NOT NULL DEFAULT 0,
                    closed INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0);
                CREATE TABLE conversation (id TEXT PRIMARY KEY, project INTEGER NOT NULL REFERENCES project(id), folder TEXT NOT NULL,
                    session TEXT NOT NULL, title TEXT NOT NULL, renamed INTEGER NOT NULL, model TEXT NOT NULL, effort TEXT NOT NULL, mode TEXT NOT NULL,
                    created REAL NOT NULL, used REAL NOT NULL, pinned INTEGER NOT NULL, hidden INTEGER NOT NULL, unread INTEGER NOT NULL,
                    failed INTEGER NOT NULL, ran INTEGER NOT NULL, context TEXT NOT NULL, file TEXT NOT NULL, file_size INTEGER NOT NULL,
                    file_time INTEGER NOT NULL, history TEXT NOT NULL, history_to INTEGER NOT NULL, read_to INTEGER NOT NULL);
                CREATE INDEX conversation_session ON conversation(session);
                CREATE TABLE item (conversation TEXT NOT NULL, number INTEGER NOT NULL, id TEXT NOT NULL, content TEXT NOT NULL,
                    words INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (conversation, number), UNIQUE (conversation, id));
                CREATE TABLE draft (conversation TEXT PRIMARY KEY, text TEXT NOT NULL);
                CREATE TABLE room (model TEXT PRIMARY KEY, tokens REAL NOT NULL);
                CREATE TABLE permission_log (conversation TEXT NOT NULL, time REAL NOT NULL, tool TEXT NOT NULL, what TEXT NOT NULL, answer TEXT NOT NULL);
                CREATE TABLE indexed (conversation TEXT PRIMARY KEY, place INTEGER NOT NULL);
                CREATE VIRTUAL TABLE fts_item USING fts5(text, conversation UNINDEXED, place UNINDEXED, time UNINDEXED, file UNINDEXED,
                    tokenize = 'unicode61 remove_diacritics 2');
                PRAGMA user_version = 1;)");
            // All there were until then were Claude's.
            if (version < 2) Execute(m_db, R"(
                ALTER TABLE conversation ADD COLUMN agent TEXT NOT NULL DEFAULT 'claude';
                PRAGMA user_version = 2;)");
            if (version < 3) Execute(m_db, R"(
                ALTER TABLE draft ADD COLUMN files TEXT NOT NULL DEFAULT '';
                CREATE TABLE waiting (conversation TEXT NOT NULL, number INTEGER NOT NULL, content TEXT NOT NULL, PRIMARY KEY (conversation, number));
                PRAGMA user_version = 3;)");
            if (version < 4) Execute(m_db, R"(
                ALTER TABLE project ADD COLUMN cpu_limit INTEGER NOT NULL DEFAULT 0;
                ALTER TABLE project ADD COLUMN memory_limit INTEGER NOT NULL DEFAULT 0;
                ALTER TABLE project ADD COLUMN full_speed INTEGER NOT NULL DEFAULT 0;
                PRAGMA user_version = 4;)");
            if (version < 5) Execute(m_db, R"(
                CREATE TABLE worktree (folder TEXT PRIMARY KEY COLLATE NOCASE, project TEXT NOT NULL, branch TEXT NOT NULL, base TEXT NOT NULL);
                PRAGMA user_version = 5;)");
            // The left side has only what the user has added (-1 is Ui::Project::Kept).
            if (version < 6) Execute(m_db, R"(
                UPDATE project SET hidden = 1 WHERE position <> -1;
                DELETE FROM fts_item WHERE substr(place, 1, 1) = '@' AND conversation IN
                    (SELECT c.id FROM conversation c JOIN project p ON p.id = c.project WHERE p.hidden);
                DELETE FROM indexed WHERE conversation IN
                    (SELECT c.id FROM conversation c JOIN project p ON p.id = c.project WHERE p.hidden);
                PRAGMA user_version = 6;)");
            if (version < 7) Execute(m_db, R"(
                CREATE TABLE reply (id TEXT PRIMARY KEY, conversation TEXT NOT NULL, time REAL NOT NULL, model TEXT NOT NULL, effort TEXT NOT NULL,
                    fresh REAL NOT NULL, kept REAL NOT NULL, cached REAL NOT NULL, output REAL NOT NULL) WITHOUT ROWID;
                CREATE INDEX reply_conversation ON reply(conversation);
                CREATE TABLE counted (file TEXT PRIMARY KEY, place INTEGER NOT NULL);
                PRAGMA user_version = 7;)");
            if (version < 8) Execute(m_db, R"(
                CREATE TABLE deleted (conversation TEXT PRIMARY KEY, project INTEGER NOT NULL, session TEXT NOT NULL);
                PRAGMA user_version = 8;)");
            if (version < 9) Execute(m_db, R"(
                CREATE TABLE choices (agent TEXT PRIMARY KEY, models TEXT NOT NULL, modes TEXT NOT NULL);
                PRAGMA user_version = 9;)");
            // The places were those of all projects. Now they are only for the
            // favorites, and nobody has chosen one yet.
            if (version < 10) Execute(m_db, R"(
                UPDATE project SET position = -1 WHERE position > 0;
                PRAGMA user_version = 10;)");
            // A line for each folder.
            if (version < 11) Execute(m_db, R"(
                ALTER TABLE project ADD COLUMN folders TEXT NOT NULL DEFAULT '';
                ALTER TABLE project ADD COLUMN instructions TEXT NOT NULL DEFAULT '';
                PRAGMA user_version = 11;)");
            // The servers of a project as JSON, which Agentur had before its terminals; no longer read.
            if (version < 12) Execute(m_db, R"(
                ALTER TABLE project ADD COLUMN servers TEXT NOT NULL DEFAULT '';
                PRAGMA user_version = 12;)");
            // Until then each had a branch of its own.
            if (version < 13) Execute(m_db, R"(
                ALTER TABLE worktree ADD COLUMN own INTEGER NOT NULL DEFAULT 1;
                PRAGMA user_version = 13;)");
            if (version < 14) Execute(m_db, R"(
                CREATE TABLE terminal (id TEXT PRIMARY KEY, project INTEGER NOT NULL, number INTEGER NOT NULL, title TEXT NOT NULL, renamed INTEGER NOT NULL,
                    asked TEXT NOT NULL, folder TEXT NOT NULL, created REAL NOT NULL, used REAL NOT NULL, pinned INTEGER NOT NULL, hidden INTEGER NOT NULL,
                    conversation TEXT NOT NULL, output TEXT NOT NULL DEFAULT '');
                PRAGMA user_version = 14;)");
        });
    }

    void Store::Together(std::function<void()> const& work)
    {
        if (m_together) return work();
        Execute(m_db, "BEGIN IMMEDIATE");
        ++m_together;
        try
        {
            work();
            --m_together;
            Execute(m_db, "COMMIT");
        }
        catch (...)
        {
            m_together = 0;
            sqlite3_exec(m_db, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
    }

    // --------------------------------------------------------------- projects

    std::vector<ProjectRecord> Store::Projects()
    {
        std::vector<ProjectRecord> projects;
        Statement s(m_db, "SELECT id, folder, position, closed, hidden, cpu_limit, memory_limit, full_speed, folders, instructions FROM project ORDER BY id");
        while (s.Step())
        {
            ProjectRecord p;
            p.Id = s.Int();
            p.Folder = s.Text();
            p.Position = static_cast<int>(s.Int());
            p.Closed = s.Bool();
            p.Hidden = s.Bool();
            p.CpuLimit = static_cast<int>(s.Int());
            p.MemoryLimit = static_cast<int>(s.Int());
            p.FullSpeed = s.Bool();
            p.Folders = Instructions::Split(s.Text());
            p.Instructions = s.Text();
            projects.push_back(std::move(p));
        }
        return projects;
    }

    ProjectRecord Store::ProjectFor(std::wstring const& folder)
    {
        (Statement(m_db, "INSERT OR IGNORE INTO project (folder, hidden) VALUES (?, 1)") << folder).Run();
        // NOCASE knows only a to z, which is what the table goes by too.
        Statement s(m_db, "SELECT id, folder, position, closed, hidden, cpu_limit, memory_limit, full_speed, folders, instructions FROM project WHERE folder = ?");
        s << folder;
        ProjectRecord p;
        if (s.Step())
        {
            p.Id = s.Int();
            p.Folder = s.Text();
            p.Position = static_cast<int>(s.Int());
            p.Closed = s.Bool();
            p.Hidden = s.Bool();
            p.CpuLimit = static_cast<int>(s.Int());
            p.MemoryLimit = static_cast<int>(s.Int());
            p.FullSpeed = s.Bool();
            p.Folders = Instructions::Split(s.Text());
            p.Instructions = s.Text();
        }
        return p;
    }

    void Store::Put(ProjectRecord const& p)
    {
        (Statement(m_db, "UPDATE project SET position = ?, closed = ?, hidden = ?, cpu_limit = ?, memory_limit = ?, full_speed = ?, folders = ?, instructions = ? WHERE id = ?")
            << p.Position << p.Closed << p.Hidden << p.CpuLimit << p.MemoryLimit << p.FullSpeed << Instructions::Join(p.Folders) << p.Instructions << p.Id).Run();
    }

    void Store::Put(WorktreeRecord const& w)
    {
        (Statement(m_db, "INSERT OR REPLACE INTO worktree (folder, project, branch, base, own) VALUES (?, ?, ?, ?, ?)") << w.Folder << w.Project << w.Branch << w.Base << w.Own).Run();
    }

    void Store::Clear()
    {
        // What is only marked as free could still be read in the file.
        Execute(m_db, "PRAGMA secure_delete = ON;");
        Together([&]
        {
            Execute(m_db, "DELETE FROM item; DELETE FROM draft; DELETE FROM waiting; DELETE FROM permission_log; DELETE FROM reply; DELETE FROM counted; DELETE FROM indexed; DELETE FROM fts_item; DELETE FROM conversation; DELETE FROM deleted; DELETE FROM terminal;");
        });
        Execute(m_db, "INSERT INTO fts_item(fts_item) VALUES('optimize'); VACUUM; PRAGMA wal_checkpoint(TRUNCATE);");
    }

    void Store::RemoveWorktree(std::wstring const& folder) { (Statement(m_db, "DELETE FROM worktree WHERE folder = ?") << folder).Run(); }

    std::vector<WorktreeRecord> Store::Worktrees()
    {
        std::vector<WorktreeRecord> all;
        Statement s(m_db, "SELECT folder, project, branch, base, own FROM worktree");
        while (s.Step())
        {
            WorktreeRecord w;
            w.Folder = s.Text();
            w.Project = s.Text();
            w.Branch = s.Text();
            w.Base = s.Text();
            w.Own = s.Bool();
            all.push_back(std::move(w));
        }
        return all;
    }

    // -------------------------------------------------------------- terminals

    std::vector<TerminalRecord> Store::Terminals()
    {
        std::vector<TerminalRecord> all;
        Statement s(m_db, "SELECT id, project, number, title, renamed, asked, folder, created, used, pinned, hidden, conversation FROM terminal ORDER BY project, number");
        while (s.Step())
        {
            TerminalRecord t;
            t.Id = s.Text();
            t.Project = s.Int();
            t.Number = static_cast<int>(s.Int());
            t.Title = s.Text();
            t.Renamed = s.Bool();
            t.Asked = s.Text();
            t.Folder = s.Text();
            t.Created = s.Real();
            t.Used = s.Real();
            t.Pinned = s.Bool();
            t.Hidden = s.Bool();
            t.Conversation = s.Text();
            all.push_back(std::move(t));
        }
        return all;
    }

    void Store::Put(TerminalRecord const& t)
    {
        (Statement(m_db, "INSERT INTO terminal (id, project, number, title, renamed, asked, folder, created, used, pinned, hidden, conversation) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) ON CONFLICT(id) DO UPDATE SET project = excluded.project, number = excluded.number, "
                         "title = excluded.title, renamed = excluded.renamed, asked = excluded.asked, folder = excluded.folder, created = excluded.created, "
                         "used = excluded.used, pinned = excluded.pinned, hidden = excluded.hidden, conversation = excluded.conversation")
            << t.Id << t.Project << t.Number << t.Title << t.Renamed << t.Asked << t.Folder << t.Created << t.Used << t.Pinned << t.Hidden << t.Conversation).Run();
    }

    void Store::PutOutput(std::wstring const& terminal, std::wstring const& output)
    {
        (Statement(m_db, "UPDATE terminal SET output = ? WHERE id = ?") << output << terminal).Run();
    }

    std::wstring Store::Output(std::wstring const& terminal)
    {
        Statement s(m_db, "SELECT output FROM terminal WHERE id = ?");
        s << terminal;
        return s.Step() ? s.Text() : std::wstring();
    }

    void Store::DeleteTerminal(std::wstring const& terminal)
    {
        Execute(m_db, "PRAGMA secure_delete = ON;");
        (Statement(m_db, "DELETE FROM terminal WHERE id = ?") << terminal).Run();
    }

    // ---------------------------------------------------------- conversations

    std::vector<ConversationRecord> Store::Conversations()
    {
        std::vector<ConversationRecord> all;
        Statement s(m_db, std::string("SELECT ") + ConversationColumns + " FROM conversation ORDER BY used");
        while (s.Step())
        {
            ConversationRecord c;
            c.Id = s.Text();
            c.Project = s.Int();
            c.Folder = s.Text();
            c.SessionId = s.Text();
            c.Title = s.Text();
            c.Renamed = s.Bool();
            c.Model = s.Text();
            c.Effort = s.Text();
            c.Mode = s.Text();
            c.Created = s.Real();
            c.Used = s.Real();
            c.Pinned = s.Bool();
            c.Hidden = s.Bool();
            c.Unread = s.Bool();
            c.Failed = s.Bool();
            c.Ran = s.Bool();
            c.Context = s.Text();
            c.File = s.Text();
            c.FileSize = s.Int();
            c.FileTime = s.Int();
            c.History = s.Text();
            c.HistoryTo = s.Int();
            c.ReadTo = s.Int();
            c.Agent = s.Text();
            all.push_back(std::move(c));
        }
        return all;
    }

    void Store::Put(ConversationRecord const& c)
    {
        Statement s(m_db, std::string("INSERT OR REPLACE INTO conversation (") + ConversationColumns +
                              ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        s << c.Id << c.Project << c.Folder << c.SessionId << c.Title << c.Renamed << c.Model << c.Effort << c.Mode << c.Created << c.Used << c.Pinned
          << c.Hidden << c.Unread << c.Failed << c.Ran << c.Context << c.File << c.FileSize << c.FileTime << c.History << c.HistoryTo << c.ReadTo << c.Agent;
        s.Run();
    }

    void Store::Delete(ConversationRecord const& c)
    {
        Execute(m_db, "PRAGMA secure_delete = ON;");
        Together([&]
        {
            (Statement(m_db, "INSERT OR REPLACE INTO deleted (conversation, project, session) VALUES (?, ?, ?)") << c.Id << c.Project << c.SessionId).Run();
            for (auto table : { "item", "draft", "waiting", "permission_log", "indexed", "fts_item" })
                (Statement(m_db, std::string("DELETE FROM ") + table + " WHERE conversation = ?") << c.Id).Run();
            (Statement(m_db, "DELETE FROM conversation WHERE id = ?") << c.Id).Run();
        });
    }

    std::map<std::wstring, std::wstring> Store::Deleted()
    {
        std::map<std::wstring, std::wstring> all;
        Statement s(m_db, "SELECT conversation, session FROM deleted");
        while (s.Step())
        {
            auto id = s.Text();
            all[id] = s.Text();
        }
        return all;
    }

    void Store::PutItem(std::wstring const& conversation, Chat::Item const& item)
    {
        Together([&]
        {
            long long number = 0, words = 0;
            {
                Statement s(m_db, "SELECT number, words FROM item WHERE conversation = ? AND id = ?");
                s << conversation << item.Id;
                if (s.Step())
                {
                    number = s.Int();
                    words = s.Int();
                }
            }
            if (number)
                (Statement(m_db, "UPDATE item SET content = ? WHERE conversation = ? AND number = ?") << Packed(item) << conversation << number).Run();
            else
            {
                (Statement(m_db, "INSERT INTO item (conversation, number, id, content) SELECT ?1, COALESCE(MAX(number), 0) + 1, ?2, ?3 "
                                 "FROM item WHERE conversation = ?1")
                 << conversation << item.Id << Packed(item))
                    .Run();
                number = NumberOf(conversation, item.Id);
            }

            bool file = item.Kind == Chat::Kind::Activity && (item.Name == L"Edit" || item.Name == L"Write" || item.Name == L"MultiEdit");
            if (words || item.State == Chat::State::Running) return;
            if (!file && item.Kind != Chat::Kind::User && item.Kind != Chat::Kind::Answer) return;
            auto text = file ? Json::TextOf(item.Input, L"file_path") : Chat::WithoutNotes(item.Text);
            if (text.empty()) return;
            (Statement(m_db, "INSERT INTO fts_item (text, conversation, place, time, file) VALUES (?, ?, ?, ?, ?)")
             << text << conversation << item.Id << item.Started << file)
                .Run();
            (Statement(m_db, "UPDATE item SET words = ? WHERE conversation = ? AND number = ?")
             << static_cast<long long>(sqlite3_last_insert_rowid(m_db)) << conversation << number)
                .Run();
        });
    }

    void Store::RemoveItem(std::wstring const& conversation, std::wstring const& id)
    {
        Together([&]
        {
            (Statement(m_db, "DELETE FROM fts_item WHERE rowid = (SELECT words FROM item WHERE conversation = ? AND id = ?)") << conversation << id).Run();
            (Statement(m_db, "DELETE FROM item WHERE conversation = ? AND id = ?") << conversation << id).Run();
        });
    }

    namespace
    {
        std::optional<Chat::Item> Unpacked(std::wstring const& content)
        {
            auto value = Json::Parse(content);
            if (!value) return std::nullopt;
            return Chat::Item::FromJson(*value);
        }
    }

    std::optional<Chat::Item> Store::Item(std::wstring const& conversation, std::wstring const& id)
    {
        Statement s(m_db, "SELECT content FROM item WHERE conversation = ? AND id = ?");
        s << conversation << id;
        return s.Step() ? Unpacked(s.Text()) : std::nullopt;
    }

    long long Store::NumberOf(std::wstring const& conversation, std::wstring const& item)
    {
        Statement s(m_db, "SELECT number FROM item WHERE conversation = ? AND id = ?");
        s << conversation << item;
        return s.Step() ? s.Int() : 0;
    }

    ItemPage Store::ItemsBefore(std::wstring const& conversation, long long before, int count)
    {
        ItemPage page;
        Statement s(m_db, "SELECT number, content FROM item WHERE conversation = ? AND number < ? ORDER BY number DESC LIMIT ?");
        s << conversation << (before ? before : INT64_MAX) << count + 1;
        while (s.Step())
        {
            if (page.Items.size() == static_cast<size_t>(count))
            {
                page.Before = true;
                break;
            }
            auto number = s.Int();
            auto item = Unpacked(s.Text());
            page.From = number;
            if (!page.To) page.To = number;
            if (item) page.Items.push_back(std::move(*item));
        }
        std::reverse(page.Items.begin(), page.Items.end());
        page.After = before != 0;
        return page;
    }

    ItemPage Store::ItemsAfter(std::wstring const& conversation, long long after, int count)
    {
        ItemPage page;
        Statement s(m_db, "SELECT number, content FROM item WHERE conversation = ? AND number > ? ORDER BY number LIMIT ?");
        s << conversation << after << count + 1;
        while (s.Step())
        {
            if (page.Items.size() == static_cast<size_t>(count))
            {
                page.After = true;
                break;
            }
            auto number = s.Int();
            auto item = Unpacked(s.Text());
            page.To = number;
            if (!page.From) page.From = number;
            if (item) page.Items.push_back(std::move(*item));
        }
        page.Before = after != 0;
        return page;
    }

    void Store::PutDraft(std::wstring const& conversation, Agents::Message const& draft)
    {
        if (draft.Empty()) (Statement(m_db, "DELETE FROM draft WHERE conversation = ?") << conversation).Run();
        else (Statement(m_db, "INSERT OR REPLACE INTO draft (conversation, text, files) VALUES (?, ?, ?)") << conversation << draft.Text
                  << (draft.Files.empty() ? std::wstring() : Json::WriteCompact(Agents::Message::ToJson(draft.Files)))).Run();
    }

    std::map<std::wstring, Agents::Message> Store::Drafts()
    {
        std::map<std::wstring, Agents::Message> drafts;
        Statement s(m_db, "SELECT conversation, text, files FROM draft");
        while (s.Step())
        {
            auto id = s.Text();
            auto& draft = drafts[id];
            draft.Text = s.Text();
            auto files = Json::Parse(s.Text());
            draft.Files = Agents::Message::FilesIn(files ? &*files : nullptr);
        }
        return drafts;
    }

    void Store::PutWaiting(std::wstring const& conversation, std::vector<Agents::Message> const& messages)
    {
        Together([&]
        {
            (Statement(m_db, "DELETE FROM waiting WHERE conversation = ?") << conversation).Run();
            int number = 0;
            for (auto const& message : messages)
                (Statement(m_db, "INSERT INTO waiting (conversation, number, content) VALUES (?, ?, ?)") << conversation << ++number << Json::WriteCompact(message.ToJson())).Run();
        });
    }

    std::map<std::wstring, std::vector<Agents::Message>> Store::Waiting()
    {
        std::map<std::wstring, std::vector<Agents::Message>> waiting;
        Statement s(m_db, "SELECT conversation, content FROM waiting ORDER BY conversation, number");
        while (s.Step())
        {
            auto id = s.Text();
            if (auto content = Json::Parse(s.Text())) waiting[id].push_back(Agents::Message::FromJson(*content));
        }
        return waiting;
    }

    void Store::PutRoom(std::wstring const& model, double tokens)
    {
        (Statement(m_db, "INSERT OR REPLACE INTO room (model, tokens) VALUES (?, ?)") << model << tokens).Run();
    }

    std::map<std::wstring, double> Store::Rooms()
    {
        std::map<std::wstring, double> rooms;
        Statement s(m_db, "SELECT model, tokens FROM room");
        while (s.Step())
        {
            auto model = s.Text();
            rooms[model] = s.Real();
        }
        return rooms;
    }

    void Store::PutChoices(std::wstring const& agent, std::wstring const& models, std::wstring const& modes)
    {
        (Statement(m_db, "INSERT OR REPLACE INTO choices (agent, models, modes) VALUES (?, ?, ?)") << agent << models << modes).Run();
    }

    std::map<std::wstring, std::pair<std::wstring, std::wstring>> Store::Choices()
    {
        std::map<std::wstring, std::pair<std::wstring, std::wstring>> choices;
        Statement s(m_db, "SELECT agent, models, modes FROM choices");
        while (s.Step())
        {
            auto agent = s.Text(), models = s.Text();
            choices[agent] = { models, s.Text() };
        }
        return choices;
    }

    void Store::Log(std::wstring const& conversation, double time, std::wstring const& tool, std::wstring const& what, std::wstring const& answer)
    {
        (Statement(m_db, "INSERT INTO permission_log (conversation, time, tool, what, answer) VALUES (?, ?, ?, ?, ?)")
         << conversation << time << tool << what << answer)
            .Run();
    }

    std::vector<Chat::Answered> Store::Logged(int most)
    {
        std::vector<Chat::Answered> all;
        Statement s(m_db, "SELECT rowid, conversation, time, tool, what, answer FROM permission_log ORDER BY time DESC, rowid DESC");
        while (static_cast<int>(all.size()) < most && s.Step())
        {
            auto one = AnsweredFrom(s);
            if (!Chat::IsPermission(one.Tool)) continue;
            one.Input = Chat::Brief(one.Input);
            all.push_back(std::move(one));
        }
        return all;
    }

    std::optional<Chat::Answered> Store::Logged(long long number)
    {
        Statement s(m_db, "SELECT rowid, conversation, time, tool, what, answer FROM permission_log WHERE rowid = ?");
        s << number;
        return s.Step() ? std::optional(AnsweredFrom(s)) : std::nullopt;
    }

    // ----------------------------------------------------------------- tokens

    long long Store::Counted(std::wstring const& file)
    {
        Statement s(m_db, "SELECT place FROM counted WHERE file = ?");
        s << file;
        return s.Step() ? s.Int() : 0;
    }

    void Store::Count(std::wstring const& conversation, std::wstring const& file, long long to, std::vector<Usage::Reply> const& replies)
    {
        Together([&]
        {
            Statement s(m_db, "INSERT INTO reply (id, conversation, time, model, effort, fresh, kept, cached, output) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?) "
                              "ON CONFLICT (id) DO UPDATE SET fresh = max(fresh, excluded.fresh), kept = max(kept, excluded.kept), "
                              "cached = max(cached, excluded.cached), output = max(output, excluded.output)");
            for (auto const& r : replies)
            {
                s << r.Id << conversation << r.Time << r.Model << r.Effort << r.Fresh << r.Kept << r.Cached << r.Output;
                s.Run();
            }
            (Statement(m_db, "INSERT OR REPLACE INTO counted (file, place) VALUES (?, ?)") << file << to).Run();
        });
    }

    std::map<std::wstring, std::pair<double, double>> Store::Totals(std::wstring const& conversation)
    {
        Statement s(m_db, std::string("SELECT conversation, sum(fresh + kept + cached), sum(output) FROM reply") + (conversation.empty() ? "" : " WHERE conversation = ?") + " GROUP BY conversation");
        if (!conversation.empty()) s << conversation;
        std::map<std::wstring, std::pair<double, double>> all;
        while (s.Step())
        {
            auto id = s.Text();
            auto input = s.Real();
            all[id] = { input, s.Real() };
        }
        return all;
    }

    std::vector<Usage::Tokens> Store::Tokens(std::wstring const& conversation, long long project)
    {
        std::string of = !conversation.empty() ? "''" : project ? "c.shown" : "c.project";
        std::string which = !conversation.empty() ? "c.id = ?" : project ? "c.project = ?" : "p.hidden = 0";
        Statement s(m_db, "SELECT date(r.time / 1000, 'unixepoch', 'localtime') AS day, " + of + " AS its, r.model, r.effort, "
                          "sum(r.fresh + r.kept + r.cached), sum(r.cached), sum(r.output) FROM reply r JOIN (SELECT id, project, id AS shown FROM conversation "
                          "UNION ALL SELECT conversation, project, 'deleted' FROM deleted) c ON c.id = r.conversation "
                          "JOIN project p ON p.id = c.project WHERE " + which + " GROUP BY day, its, r.model, r.effort ORDER BY day");
        if (!conversation.empty()) s << conversation;
        else if (project) s << project;
        std::vector<Usage::Tokens> all;
        while (s.Step())
        {
            Usage::Tokens t;
            t.Day = s.Text();
            t.Of = s.Text();
            t.Model = s.Text();
            t.Effort = s.Text();
            t.Input = s.Real();
            t.Cached = s.Real();
            t.Output = s.Real();
            all.push_back(std::move(t));
        }
        return all;
    }

    // ----------------------------------------------------------------- search

    long long Store::Indexed(std::wstring const& conversation)
    {
        Statement s(m_db, "SELECT place FROM indexed WHERE conversation = ?");
        s << conversation;
        return s.Step() ? s.Int() : 0;
    }

    void Store::Index(std::wstring const& conversation, std::vector<Words> const& words, long long to)
    {
        Together([&]
        {
            // Read on a thread of its own, which may not have heard of it yet.
            Statement gone(m_db, "SELECT 1 FROM deleted WHERE conversation = ?");
            gone << conversation;
            if (gone.Step()) return;
            Statement s(m_db, "INSERT INTO fts_item (text, conversation, place, time, file) VALUES (?, ?, ?, ?, ?)");
            for (auto const& each : words)
            {
                s << each.Text << conversation << each.Place << each.Time << each.File;
                s.Run();
            }
            if (to) (Statement(m_db, "INSERT OR REPLACE INTO indexed (conversation, place) VALUES (?, ?)") << conversation << to).Run();
        });
    }

    std::vector<Match> Store::Search(Query const& query, int most)
    {
        std::vector<Match> matches;
        auto words = Query::ForFts(query.Words), files = Query::ForFts(query.Files);
        if (words.empty() && files.empty()) return matches;

        // Files are a condition of their own beside words, and what is looked
        // for when there are none.
        std::string sql = "SELECT conversation, place, time, snippet(fts_item, 0, char(2), char(3), '\xE2\x80\xA6', 16) FROM fts_item "
                          "WHERE fts_item MATCH ? AND file = ?";
        if (query.Before) sql += " AND time < ?";
        if (query.After) sql += " AND time >= ?";
        if (!words.empty() && !files.empty())
            sql += " AND conversation IN (SELECT conversation FROM fts_item WHERE fts_item MATCH ? AND file = 1)";
        sql += " ORDER BY rank";
        Statement s(m_db, sql);
        s << (words.empty() ? files : words) << words.empty();
        if (query.Before) s << query.Before;
        if (query.After) s << query.After;
        if (!words.empty() && !files.empty()) s << files;
        std::map<std::wstring, bool> seen;
        while (matches.size() < static_cast<size_t>(most) && s.Step())
        {
            Match match;
            match.Conversation = s.Text();
            match.Place = s.Text();
            match.Time = s.Real();
            match.Text = s.Text();
            if (std::exchange(seen[match.Conversation], true)) continue;
            matches.push_back(std::move(match));
        }
        return matches;
    }
}
