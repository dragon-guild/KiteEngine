// Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once
#include <Kite/Export.hpp>
#include <Kite/RigGraph.hpp>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Kite {

    struct RigGraphEditCommand {
        std::string Label;
        RigGraphDefinition Before;
        RigGraphDefinition After;
        uint64_t BeforeRevision = 0;
        uint64_t AfterRevision = 0;
    };

    class RigGraphEditorDocument {
    public:
        KITE_API RigGraphEditorDocument();
        ~RigGraphEditorDocument() = default;

        RigGraphEditorDocument(const RigGraphEditorDocument&) = delete;
        RigGraphEditorDocument& operator=(const RigGraphEditorDocument&) = delete;
        RigGraphEditorDocument(RigGraphEditorDocument&&) noexcept = default;
        RigGraphEditorDocument& operator=(RigGraphEditorDocument&&) noexcept = default;

        KITE_API void NewDocument(const std::string& name = "NewRigGraph",
                                  const std::string& skeletonRef = "",
                                  const std::string& rigSignature = "");
        KITE_API void LoadDefinition(RigGraphDefinition def, const std::string& filePath = "");
        KITE_API void MarkSaved(const std::string& filePath = "");
        KITE_API void SetFilePath(const std::string& filePath) { m_FilePath = filePath; }

        const RigGraphDefinition& GetDefinition() const noexcept { return m_Definition; }
        RigGraphDefinition& GetMutableDefinition() noexcept { return m_Definition; }
        const std::string& GetFilePath() const noexcept { return m_FilePath; }
        bool IsDirty() const noexcept { return m_CurrentRevision != m_SavedRevision; }
        void MarkDirty() noexcept { ++m_CurrentRevision; }
        uint64_t GetCurrentRevision() const noexcept { return m_CurrentRevision; }
        uint64_t GetSavedRevision() const noexcept { return m_SavedRevision; }

        // Bounded Undo/Redo and coalesced transactions (pure CPU, zero UI deps).
        KITE_API bool BeginTransaction();
        bool IsInTransaction() const noexcept { return m_InTransaction; }
        KITE_API RigGraphDefinition* GetTransactionCandidate();
        KITE_API bool CommitTransaction(const std::string& label = "Edit RigGraph", std::string* outError = nullptr);
        KITE_API void CancelTransaction();

        KITE_API bool Modify(const std::string& label,
                             const std::function<bool(RigGraphDefinition&)>& mutator,
                             std::string* outError = nullptr);

        KITE_API bool Undo();
        KITE_API bool Redo();
        bool CanUndo() const noexcept { return !m_InTransaction && !m_UndoStack.empty(); }
        bool CanRedo() const noexcept { return !m_InTransaction && !m_RedoStack.empty(); }
        size_t GetUndoCount() const noexcept { return m_UndoStack.size(); }
        size_t GetRedoCount() const noexcept { return m_RedoStack.size(); }

        KITE_API void SetMaxHistoryCommands(size_t maxCommands);
        KITE_API void ClearHistory();

    private:
        RigGraphDefinition m_Definition;
        std::string m_FilePath;
        uint64_t m_CurrentRevision = 0;
        uint64_t m_SavedRevision = 0;

        bool m_InTransaction = false;
        RigGraphDefinition m_TransactionBefore;
        RigGraphDefinition m_TransactionCandidate;
        uint64_t m_TransactionBeforeRevision = 0;

        std::vector<RigGraphEditCommand> m_UndoStack;
        std::vector<RigGraphEditCommand> m_RedoStack;
        size_t m_MaxCommands = 128u;
    };

} // namespace Kite
