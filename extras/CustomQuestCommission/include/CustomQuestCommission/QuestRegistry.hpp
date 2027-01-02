#pragma once

#include "CustomQuestCommission/QuestTypes.hpp"
#include "CustomQuestCommission/Types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace CustomQuestCommission {

class QuestRegistry {
public:
    QuestRegistry() = default;

    ErrorCode RegisterQuest(const QuestDescriptor& descriptor);
    ErrorCode UnregisterQuest(const std::string& quest_id, const std::string& provider_id = {});
    ErrorCode UpdateQuestDescription(const std::string& quest_id,
                                     const std::string& display_name,
                                     const std::string& description,
                                     const std::string& provider_id = {});
    ErrorCode UpdateQuest(const QuestDescriptor& descriptor);

    bool HasQuest(const std::string& quest_id) const noexcept;
    const QuestDescriptor* GetQuest(const std::string& quest_id) const noexcept;
    const QuestDescriptor* FindByNativeQuestId(uint32_t native_quest_id) const noexcept;

    std::vector<QuestDescriptor> ListAll() const;
    std::vector<QuestDescriptor> Query(const QuestQueryFilter& filter,
                                       const std::unordered_map<std::string, QuestRuntimeState>* states = nullptr) const;
    size_t RemoveByProvider(const std::string& provider_id);
    size_t Count() const noexcept { return quests_.size(); }

    void Clear();

    static ErrorCode ValidateDescriptor(const QuestDescriptor& descriptor);
    // Builds a Relink `rm_native_register_content_v1` JSON batch for all registered
    // quests with `native_quest_binding.auto_register_content == true`.
    std::string BuildRelinkContentJson() const;

private:
    std::unordered_map<std::string, QuestDescriptor> quests_;
    std::unordered_map<uint32_t, std::string> native_id_index_;
};

} // namespace CustomQuestCommission
