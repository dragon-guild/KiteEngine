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

#include <Kite/RigGraphEditorDocument.hpp>
#include <Kite/AnimationDocumentCommon.hpp>
#include <algorithm>

namespace Kite {

    RigGraphEditorDocument::RigGraphEditorDocument() {
        NewDocument("NewRigGraph");
    }

    void RigGraphEditorDocument::NewDocument(const std::string& name,
                                             const std::string& skeletonRef,
                                             const std::string& rigSignature) {
        CancelTransaction();
        m_Definition = RigGraphDefinition{};
        m_Definition.SchemaVersion = kRigGraphSchemaVersion;
        m_Definition.Id = GenerateAnimationId();
        m_Definition.Name = name.empty() ? "NewRigGraph" : name;
        m_Definition.SkeletonRef = skeletonRef;
        m_Definition.CompatibilitySignature = rigSignature;
        m_FilePath.clear();
        m_CurrentRevision = 0;
        m_SavedRevision = 0;
        ClearHistory();
    }

    void RigGraphEditorDocument::LoadDefinition(RigGraphDefinition def, const std::string& filePath) {
        CancelTransaction();
        m_Definition = std::move(def);
        m_FilePath = filePath;
        m_CurrentRevision = 0;
        m_SavedRevision = 0;
        ClearHistory();
    }

    void RigGraphEditorDocument::MarkSaved(const std::string& filePath) {
        if (!filePath.empty()) {
            m_FilePath = filePath;
        }
        m_SavedRevision = m_CurrentRevision;
    }

    bool RigGraphEditorDocument::BeginTransaction() {
        if (m_InTransaction) return false;
        m_InTransaction = true;
        m_TransactionBefore = m_Definition;
        m_TransactionCandidate = m_Definition;
        m_TransactionBeforeRevision = m_CurrentRevision;
        return true;
    }

    RigGraphDefinition* RigGraphEditorDocument::GetTransactionCandidate() {
        return m_InTransaction ? &m_TransactionCandidate : nullptr;
    }

    bool RigGraphEditorDocument::CommitTransaction(const std::string& label, std::string* outError) {
        if (!m_InTransaction) {
            if (outError) *outError = "No active RigGraph transaction";
            return false;
        }
        m_InTransaction = false;

        std::vector<std::string> errs;
        if (!m_TransactionCandidate.Validate(&errs)) {
            if (outError) *outError = errs.empty() ? "Invalid RigGraph edit" : errs.front();
            return false;
        }

        const uint64_t nextRev = m_TransactionBeforeRevision + 1u;
        RigGraphEditCommand cmd;
        cmd.Label = label.empty() ? "Edit RigGraph" : label;
        cmd.Before = std::move(m_TransactionBefore);
        cmd.After = m_TransactionCandidate;
        cmd.BeforeRevision = m_TransactionBeforeRevision;
        cmd.AfterRevision = nextRev;

        m_Definition = std::move(m_TransactionCandidate);
        m_CurrentRevision = nextRev;
        m_RedoStack.clear();
        m_UndoStack.push_back(std::move(cmd));
        while (m_UndoStack.size() > m_MaxCommands) {
            m_UndoStack.erase(m_UndoStack.begin());
        }
        return true;
    }

    void RigGraphEditorDocument::CancelTransaction() {
        m_InTransaction = false;
    }

    bool RigGraphEditorDocument::Modify(const std::string& label,
                                        const std::function<bool(RigGraphDefinition&)>& mutator,
                                        std::string* outError) {
        if (!mutator) return false;
        if (m_InTransaction) {
            return mutator(m_TransactionCandidate);
        }
        if (!BeginTransaction()) return false;
        if (!mutator(m_TransactionCandidate)) {
            CancelTransaction();
            return false;
        }
        return CommitTransaction(label, outError);
    }

    bool RigGraphEditorDocument::Undo() {
        if (m_InTransaction || m_UndoStack.empty()) return false;
        RigGraphEditCommand cmd = std::move(m_UndoStack.back());
        m_UndoStack.pop_back();
        m_Definition = cmd.Before;
        m_CurrentRevision = cmd.BeforeRevision;
        m_RedoStack.push_back(std::move(cmd));
        return true;
    }

    bool RigGraphEditorDocument::Redo() {
        if (m_InTransaction || m_RedoStack.empty()) return false;
        RigGraphEditCommand cmd = std::move(m_RedoStack.back());
        m_RedoStack.pop_back();
        m_Definition = cmd.After;
        m_CurrentRevision = cmd.AfterRevision;
        m_UndoStack.push_back(std::move(cmd));
        return true;
    }

    void RigGraphEditorDocument::SetMaxHistoryCommands(size_t maxCommands) {
        m_MaxCommands = std::max<size_t>(1u, maxCommands);
        while (m_UndoStack.size() > m_MaxCommands) {
            m_UndoStack.erase(m_UndoStack.begin());
        }
    }

    void RigGraphEditorDocument::ClearHistory() {
        m_UndoStack.clear();
        m_RedoStack.clear();
    }

} // namespace Kite
