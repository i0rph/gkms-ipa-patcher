#pragma once

#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <utility>
#include <nlohmann/json.hpp>

namespace GakumasLocal::ProduceBgm {
    // One local preference, separate from the game's save data. A device
    // identifier can change on resume. Never carry a song across run IDs.
    struct MusicRun {
        std::string id, device, asset;
    };

    class RunSelection {
        std::filesystem::path path;
        MusicRun saved;
        std::string pending;
        bool loaded = false, verified = false, mismatch = false;
        std::mutex mutex;

        void ReadOnce() {
            if (loaded) return;
            loaded = true;
            if (path.empty()) return;
            std::error_code ec;
            auto size = std::filesystem::file_size(path, ec);
            if (ec || !size || size > 4096) return;
            std::ifstream file(path, std::ios::binary);
            if (!file) return;
            auto data = nlohmann::json::parse(file, nullptr, false);
            if (!data.is_object()) return;
            for (auto name : {"run", "device", "asset"})
                if (!data.contains(name) || !data[name].is_string()) return;
            MusicRun run{data["run"].get<std::string>(), data["device"].get<std::string>(),
                         data["asset"].get<std::string>()};
            if ((!run.id.empty() || !run.device.empty()) && !run.asset.empty()) saved = std::move(run);
        }

        void Write() const {
            if (path.empty()) return;
            std::error_code ec;
            if (saved.asset.empty()) {
                std::filesystem::remove(path, ec);
                if (ec) Log::ErrorFmt("[ProduceBgm] clear run: %s", ec.message().c_str());
                return;
            }
            auto temp = path;
            temp += ".tmp";
            std::ofstream file(temp, std::ios::binary | std::ios::trunc);
            file << nlohmann::json{{"run", saved.id}, {"device", saved.device}, {"asset", saved.asset}}.dump();
            file.close();
            if (file) std::filesystem::rename(temp, path, ec);
            if (!file || ec) Log::ErrorFmt("[ProduceBgm] save run: %s",
                ec ? ec.message().c_str() : "write failed");
        }

    public:
        explicit RunSelection(std::filesystem::path file) : path(std::move(file)) {}

        void Prepare(std::string choice) {
            std::lock_guard lock(mutex);
            pending = std::move(choice);
        }
        void Login() {
            std::lock_guard lock(mutex);
            pending.clear();
            verified = mismatch = false;
        }
        // Commit only on successful creation. Previewing, backing out or
        // failing to start must not change the interrupted run on disk.
        void Started(std::string id, std::string device) {
            std::lock_guard lock(mutex);
            if (id.empty() && device.empty()) return;
            ReadOnce();
            if (pending.empty() && ((!id.empty() && saved.id == id) ||
                (id.empty() && !device.empty() && saved.device == device))) return;
            saved = {std::move(id), std::move(device), std::exchange(pending, {})};
            mismatch = false;
            verified = true;
            Write();
            Log::InfoFmt("[ProduceBgm] new run: %s", saved.asset.empty() ? "original" : "custom");
        }
        void Checked(const std::string& id, const std::string& device) {
            std::lock_guard lock(mutex);
            ReadOnce();
            if (id.empty() && device.empty()) { verified = false; return; }
            verified = !saved.asset.empty() && (!id.empty() && !saved.id.empty()
                ? id == saved.id : !device.empty() && device == saved.device);
            mismatch = !verified;
            if (!verified) return;
            if ((!id.empty() && saved.id.empty()) || (!device.empty() && device != saved.device)) {
                if (!id.empty()) saved.id = id;
                if (!device.empty()) saved.device = device;
                Write();
            }
        }
        void Resumed(const std::string& device) {
            std::lock_guard lock(mutex);
            pending.clear();
            ReadOnce();
            if (!verified || mismatch || saved.asset.empty() || device.empty() || device == saved.device) return;
            saved.device = device;
            Write();
        }
        void Finished() {
            std::lock_guard lock(mutex);
            pending.clear();
            verified = mismatch = false;
            loaded = true;
            saved = {};
            Write();
        }
        std::string ForRun(const std::string& id, const std::string& device) {
            std::lock_guard lock(mutex);
            ReadOnce();
            if (mismatch || saved.asset.empty()) return {};
            // Some versions populate only DeviceProduceUuid locally.
            verified = !id.empty() && !saved.id.empty() ? id == saved.id :
                !device.empty() && device == saved.device;
            return verified ? saved.asset : std::string{};
        }
    };

    inline RunSelection& Runs() {
        static RunSelection selection(Local::GetBasePath() / "produce-bgm-run.json");
        return selection;
    }
}
