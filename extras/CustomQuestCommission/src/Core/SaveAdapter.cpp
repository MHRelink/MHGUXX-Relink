#include "CustomQuestCommission/SaveAdapter.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace CustomQuestCommission {
namespace {

std::string EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

// Lightweight self-contained JSON tokenizer/parser for versioned CQC sidecar saves.
class MiniJson {
public:
    explicit MiniJson(const std::string& text) : s_(text) {}

    void SkipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    bool Consume(char c) {
        SkipWs();
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool AtEnd() { SkipWs(); return pos_ == s_.size(); }

    char Peek() {
        SkipWs();
        return pos_ < s_.size() ? s_[pos_] : '\0';
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (pos_ >= s_.size() || s_[pos_] != '\"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '\"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                char e = s_[pos_++];
                switch (e) {
                    case '\"': out += '\"'; break;
                    case '\\': out += '\\'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    default: out += e; break;
                }
            } else {
                out += c;
            }
        }
        return false;
    }

    bool ParseUint(uint64_t& out) {
        SkipWs();
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
        uint64_t v = 0;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            const unsigned digit = static_cast<unsigned>(s_[pos_++] - '0');
            if (v > (UINT64_MAX - digit) / 10u) return false;
            v = v * 10u + digit;
        }
        out = v;
        return true;
    }

    bool ParseBool(bool& out) {
        SkipWs();
        if (s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = true;
            return true;
        }
        if (s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool SkipValue() {
        const char ch = Peek();
        if (ch == '\"') {
            std::string tmp;
            return ParseString(tmp);
        }
        if (ch == '{') {
            Consume('{');
            if (Peek() == '}') { Consume('}'); return true; }
            for (;;) {
                std::string k;
                if (!ParseString(k) || !Consume(':') || !SkipValue()) return false;
                if (Consume('}')) return true;
                if (!Consume(',')) return false;
            }
        }
        if (ch == '[') {
            Consume('[');
            if (Peek() == ']') { Consume(']'); return true; }
            for (;;) {
                if (!SkipValue()) return false;
                if (Consume(']')) return true;
                if (!Consume(',')) return false;
            }
        }
        if (std::isdigit(static_cast<unsigned char>(ch)) || ch == '-') {
            if (ch == '-') ++pos_;
            uint64_t tmp = 0;
            return ParseUint(tmp);
        }
        bool b = false;
        if (ParseBool(b)) return true;
        if (s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            return true;
        }
        return false;
    }

    bool ParseStringArray(std::vector<std::string>& out) {
        out.clear();
        if (!Consume('[')) return false;
        if (Peek() == ']') { Consume(']'); return true; }
        for (;;) {
            std::string v;
            if (!ParseString(v)) return false;
            out.push_back(std::move(v));
            if (Consume(']')) return true;
            if (!Consume(',')) return false;
        }
    }

private:
    const std::string& s_;
    size_t pos_ = 0;
};

template <typename MapT>
void WriteUintMap(std::ostringstream& os, const MapT& m) {
    os << "{";
    std::vector<std::string> keys;
    keys.reserve(m.size());
    for (const auto& kv : m) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for (size_t i = 0; i < keys.size(); ++i) {
        if (i > 0) os << ",";
        os << "\"" << EscapeJson(keys[i]) << "\":" << m.at(keys[i]);
    }
    os << "}";
}

void WriteStringSet(std::ostringstream& os, const std::unordered_set<std::string>& set) {
    os << "[";
    std::vector<std::string> vals(set.begin(), set.end());
    std::sort(vals.begin(), vals.end());
    for (size_t i = 0; i < vals.size(); ++i) {
        if (i > 0) os << ",";
        os << "\"" << EscapeJson(vals[i]) << "\"";
    }
    os << "]";
}

} // namespace

std::string SaveAdapter::SidecarPathForSlot(uint8_t slot) {
    return "save_0/cqc-state-slot" + std::to_string(slot) + ".json";
}

std::string SaveAdapter::Serialize(const ProgressionState& p,
                                   const QuestLifecycle& quests,
                                   const CommissionLifecycle& commissions) {
    std::ostringstream os;
    os << "{\"schema_version\":" << kSchemaVersion
       << ",\"hunter_rank\":" << p.hunter_rank
       << ",\"quest_completions\":";
    WriteUintMap(os, p.quest_completions);
    os << ",\"commission_completions\":";
    WriteUintMap(os, p.commission_completions);
    os << ",\"flags\":";
    WriteStringSet(os, p.flags);
    os << ",\"unlocked_urgent_quests\":";
    WriteStringSet(os, p.unlocked_urgent_quests);
    os << ",\"unlocked_facilities\":";
    WriteStringSet(os, p.unlocked_facilities);
    os << ",\"claimed_one_time_rewards\":";
    WriteStringSet(os, p.claimed_one_time_rewards);

    // Star tiers
    os << ",\"unlocked_star_tiers\":{";
    std::vector<uint32_t> cats;
    for (const auto& kv : p.unlocked_star_tiers) cats.push_back(kv.first);
    std::sort(cats.begin(), cats.end());
    for (size_t i = 0; i < cats.size(); ++i) {
        if (i > 0) os << ",";
        os << "\"" << cats[i] << "\":" << static_cast<unsigned>(p.unlocked_star_tiers.at(cats[i]));
    }
    os << "}";

    // Quest states
    os << ",\"quests\":[";
    std::vector<std::string> qkeys;
    for (const auto& kv : quests.AllStates()) qkeys.push_back(kv.first);
    std::sort(qkeys.begin(), qkeys.end());
    for (size_t i = 0; i < qkeys.size(); ++i) {
        const auto& qs = quests.AllStates().at(qkeys[i]);
        if (i > 0) os << ",";
        os << "{\"quest_id\":\"" << EscapeJson(qs.quest_id) << "\""
           << ",\"state\":" << static_cast<uint32_t>(qs.state)
           << ",\"unlocked\":" << (qs.unlocked ? "true" : "false")
           << ",\"completion_count\":" << qs.completion_count
           << ",\"failure_count\":" << qs.failure_count
           << ",\"cancel_count\":" << qs.cancel_count << "}";
    }
    os << "]";

    // Commission states
    os << ",\"commissions\":[";
    std::vector<std::string> ckeys;
    for (const auto& kv : commissions.AllStates()) ckeys.push_back(kv.first);
    std::sort(ckeys.begin(), ckeys.end());
    for (size_t i = 0; i < ckeys.size(); ++i) {
        const auto& cs = commissions.AllStates().at(ckeys[i]);
        if (i > 0) os << ",";
        os << "{\"commission_id\":\"" << EscapeJson(cs.commission_id) << "\""
           << ",\"state\":" << static_cast<uint32_t>(cs.state)
           << ",\"completion_count\":" << cs.completion_count
           << ",\"accepted_count\":" << cs.accepted_count
           << ",\"elapsed_seconds\":" << cs.elapsed_seconds
           << ",\"completed_linked_quest_ids\":[";
        for (size_t j = 0; j < cs.completed_linked_quest_ids.size(); ++j) {
            if (j > 0) os << ",";
            os << "\"" << EscapeJson(cs.completed_linked_quest_ids[j]) << "\"";
        }
        os << "],\"objective_progress\":[";
        for (size_t j = 0; j < cs.objective_progress.size(); ++j) {
            const auto& op = cs.objective_progress[j];
            if (j > 0) os << ",";
            os << "{\"objective_id\":\"" << EscapeJson(op.objective_id) << "\""
               << ",\"current\":" << op.current
               << ",\"required\":" << op.required
               << ",\"completed\":" << (op.completed ? "true" : "false") << "}";
        }
        os << "]}";
    }
    os << "]}";
    return os.str();
}

ErrorCode SaveAdapter::Deserialize(const std::string& json_text,
                                   ProgressionState& out_progression,
                                   std::vector<QuestRuntimeState>& out_quests,
                                   std::vector<CommissionRuntimeState>& out_commissions) {
    out_progression = ProgressionState{};
    out_quests.clear();
    out_commissions.clear();

    MiniJson j(json_text);
    if (!j.Consume('{')) return ErrorCode::ParseError;

    uint64_t schema = 0;
    if (j.Peek() == '}') return ErrorCode::ParseError;

    for (;;) {
        std::string key;
        if (!j.ParseString(key) || !j.Consume(':')) return ErrorCode::ParseError;

        if (key == "schema_version") {
            if (!j.ParseUint(schema) || schema != kSchemaVersion) return ErrorCode::ParseError;
        } else if (key == "hunter_rank") {
            uint64_t hr = 1;
            if (!j.ParseUint(hr)) return ErrorCode::ParseError;
            out_progression.hunter_rank = static_cast<uint16_t>(hr);
        } else if (key == "quest_completions" || key == "commission_completions" || key == "unlocked_star_tiers") {
            if (!j.Consume('{')) return ErrorCode::ParseError;
            if (j.Peek() != '}') {
                for (;;) {
                    std::string mk;
                    uint64_t mv = 0;
                    if (!j.ParseString(mk) || !j.Consume(':') || !j.ParseUint(mv)) return ErrorCode::ParseError;
                    if (key == "quest_completions") {
                        out_progression.quest_completions[mk] = static_cast<uint32_t>(mv);
                    } else if (key == "commission_completions") {
                        out_progression.commission_completions[mk] = static_cast<uint32_t>(mv);
                    } else {
                        MiniJson key_reader(mk);
                        uint64_t cat = 0;
                        if (!key_reader.ParseUint(cat) || !key_reader.AtEnd() || cat > UINT32_MAX || mv > UINT8_MAX)
                            return ErrorCode::ParseError;
                        out_progression.unlocked_star_tiers[cat] = static_cast<uint8_t>(mv);
                    }
                    if (j.Consume('}')) break;
                    if (!j.Consume(',')) return ErrorCode::ParseError;
                }
            } else {
                j.Consume('}');
            }
        } else if (key == "flags" || key == "unlocked_urgent_quests" ||
                   key == "unlocked_facilities" || key == "claimed_one_time_rewards") {
            std::vector<std::string> arr;
            if (!j.ParseStringArray(arr)) return ErrorCode::ParseError;
            auto& dst = (key == "flags") ? out_progression.flags
                        : (key == "unlocked_urgent_quests") ? out_progression.unlocked_urgent_quests
                        : (key == "unlocked_facilities") ? out_progression.unlocked_facilities
                        : out_progression.claimed_one_time_rewards;
            for (auto& v : arr) dst.insert(std::move(v));
        } else if (key == "quests") {
            if (!j.Consume('[')) return ErrorCode::ParseError;
            if (j.Peek() != ']') {
                for (;;) {
                    if (!j.Consume('{')) return ErrorCode::ParseError;
                    QuestRuntimeState qs;
                    if (j.Peek() != '}') {
                        for (;;) {
                            std::string qk;
                            if (!j.ParseString(qk) || !j.Consume(':')) return ErrorCode::ParseError;
                            if (qk == "quest_id") {
                                if (!j.ParseString(qs.quest_id)) return ErrorCode::ParseError;
                            } else if (qk == "state") {
                                uint64_t v = 0;
                                if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                if (v > static_cast<uint32_t>(QuestState::Cancelled)) return ErrorCode::ParseError;
                                qs.state = static_cast<QuestState>(v);
                            } else if (qk == "unlocked") {
                                if (!j.ParseBool(qs.unlocked)) return ErrorCode::ParseError;
                            } else if (qk == "completion_count") {
                                uint64_t v = 0;
                                if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                qs.completion_count = static_cast<uint32_t>(v);
                            } else if (qk == "failure_count") {
                                uint64_t v = 0;
                                if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                qs.failure_count = static_cast<uint32_t>(v);
                            } else if (qk == "cancel_count") {
                                uint64_t v = 0;
                                if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                qs.cancel_count = static_cast<uint32_t>(v);
                            } else {
                                if (!j.SkipValue()) return ErrorCode::ParseError;
                            }
                            if (j.Consume('}')) break;
                            if (!j.Consume(',')) return ErrorCode::ParseError;
                        }
                    } else {
                        j.Consume('}');
                    }
                    if (!qs.quest_id.empty()) out_quests.push_back(std::move(qs));
                    if (j.Consume(']')) break;
                    if (!j.Consume(',')) return ErrorCode::ParseError;
                }
            } else {
                j.Consume(']');
            }
        } else if (key == "commissions") {
            if (!j.Consume('[')) return ErrorCode::ParseError;
            if (j.Peek() != ']') {
                for (;;) {
                    if (!j.Consume('{')) return ErrorCode::ParseError;
                    CommissionRuntimeState cs;
                    if (j.Peek() != '}') {
                        for (;;) {
                            std::string ck;
                            if (!j.ParseString(ck) || !j.Consume(':')) return ErrorCode::ParseError;
                            if (ck == "commission_id") {
                                if (!j.ParseString(cs.commission_id)) return ErrorCode::ParseError;
                            } else if (ck == "state") {
                                uint64_t v = 0;
                                if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                if (v > static_cast<uint32_t>(CommissionState::Repeatable)) return ErrorCode::ParseError;
                                cs.state = static_cast<CommissionState>(v);
                            } else if (ck == "completion_count") {
                                uint64_t v = 0;
                                if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                cs.completion_count = static_cast<uint32_t>(v);
                            } else if (ck == "elapsed_seconds") {
                                if (!j.ParseUint(cs.elapsed_seconds) || cs.elapsed_seconds > UINT32_MAX)
                                    return ErrorCode::ParseError;
                            } else if (ck == "accepted_count") {
                                uint64_t v = 0;
                                if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                cs.accepted_count = static_cast<uint32_t>(v);
                            } else if (ck == "completed_linked_quest_ids") {
                                if (!j.ParseStringArray(cs.completed_linked_quest_ids)) return ErrorCode::ParseError;
                            } else if (ck == "objective_progress") {
                                if (!j.Consume('[')) return ErrorCode::ParseError;
                                if (j.Peek() != ']') {
                                    for (;;) {
                                        if (!j.Consume('{')) return ErrorCode::ParseError;
                                        CommissionObjectiveProgress op;
                                        if (j.Peek() != '}') {
                                            for (;;) {
                                                std::string ok;
                                                if (!j.ParseString(ok) || !j.Consume(':')) return ErrorCode::ParseError;
                                                if (ok == "objective_id") {
                                                    if (!j.ParseString(op.objective_id)) return ErrorCode::ParseError;
                                                } else if (ok == "current") {
                                                    uint64_t v = 0;
                                                    if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                                    op.current = static_cast<uint32_t>(v);
                                                } else if (ok == "required") {
                                                    uint64_t v = 0;
                                                    if (!j.ParseUint(v)) return ErrorCode::ParseError;
                                                    op.required = static_cast<uint32_t>(v);
                                                } else if (ok == "completed") {
                                                    if (!j.ParseBool(op.completed)) return ErrorCode::ParseError;
                                                } else {
                                                    if (!j.SkipValue()) return ErrorCode::ParseError;
                                                }
                                                if (j.Consume('}')) break;
                                                if (!j.Consume(',')) return ErrorCode::ParseError;
                                            }
                                        } else {
                                            j.Consume('}');
                                        }
                                        cs.objective_progress.push_back(std::move(op));
                                        if (j.Consume(']')) break;
                                        if (!j.Consume(',')) return ErrorCode::ParseError;
                                    }
                                } else {
                                    j.Consume(']');
                                }
                            } else {
                                if (!j.SkipValue()) return ErrorCode::ParseError;
                            }
                            if (j.Consume('}')) break;
                            if (!j.Consume(',')) return ErrorCode::ParseError;
                        }
                    } else {
                        j.Consume('}');
                    }
                    if (!cs.commission_id.empty()) out_commissions.push_back(std::move(cs));
                    if (j.Consume(']')) break;
                    if (!j.Consume(',')) return ErrorCode::ParseError;
                }
            } else {
                j.Consume(']');
            }
        } else {
            if (!j.SkipValue()) return ErrorCode::ParseError;
        }

        if (j.Consume('}')) break;
        if (!j.Consume(',')) return ErrorCode::ParseError;
    }

    return schema == kSchemaVersion && j.AtEnd() ? ErrorCode::Ok : ErrorCode::ParseError;
}

ErrorCode SaveAdapter::SaveToHost(IQuestHostBridge* bridge,
                                  uint8_t slot,
                                  const ProgressionState& progression,
                                  const QuestLifecycle& quests,
                                  const CommissionLifecycle& commissions) {
    if (!bridge) return ErrorCode::HostUnavailable;
    if (slot >= 3) return ErrorCode::InvalidArgument;
    const std::string data = Serialize(progression, quests, commissions);
    if (data.size() > kMaxSaveBytes) return ErrorCode::SaveError;
    return bridge->SaveWriteTx(SidecarPathForSlot(slot), data);
}

ErrorCode SaveAdapter::LoadFromHost(IQuestHostBridge* bridge,
                                    uint8_t slot,
                                    ProgressionState& out_progression,
                                    QuestLifecycle& quests,
                                    CommissionLifecycle& commissions) {
    if (!bridge) return ErrorCode::HostUnavailable;
    if (slot >= 3) return ErrorCode::InvalidArgument;
    if (bridge->SaveRecover() != ErrorCode::Ok) return ErrorCode::SaveError;
    std::string raw;
    const ErrorCode rc = bridge->SaveRead(SidecarPathForSlot(slot), raw);
    if (rc != ErrorCode::Ok) return rc;

    std::vector<QuestRuntimeState> qstates;
    std::vector<CommissionRuntimeState> cstates;
    const ErrorCode pc = Deserialize(raw, out_progression, qstates, cstates);
    if (pc != ErrorCode::Ok) return pc;

    quests.ResetForLoad();
    commissions.ResetForLoad();
    for (const auto& qs : qstates) {
        quests.ImportState(qs);
    }
    for (const auto& cs : cstates) {
        commissions.ImportState(cs);
    }
    return ErrorCode::Ok;
}

} // namespace CustomQuestCommission
