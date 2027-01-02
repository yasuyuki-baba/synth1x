#pragma once

#include <vector>
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <algorithm>

// Band-limited waveform storage and fixed-point readout shared by the engine
// and the editor. Each bank indexes the same immutable waveform samples.

namespace synth1x
{
    // Synth1-compatible phase accumulator constants.
    // Synth1 AU uses a 27-bit fixed-point phase accumulator and masks with 0x07ffffff.
    constexpr uint32_t kPhaseBits27  = 27u;
    constexpr uint32_t kPhaseScale27 = 1u << kPhaseBits27;
    constexpr uint32_t kPhaseMask27  = 0x07ffffffu;

    struct WaveTableInfo
    {
        // data[] 内の開始オフセット（サンプル単位）
        std::size_t offset = 0;
        // このテーブルの長さ（サンプル数）
        std::size_t length = 0;
        // このテーブルが有効な境界周波数 [Hz]。
        // freq <= freqBorder であればこのテーブル候補になる。
        float freqBorderHz = 0.0f;
    };

    struct ShapeTables
    {
        // この shape 用の bandlimited テーブル群
        std::vector<WaveTableInfo> infos;
        // すべてのテーブルを連結したサンプル配列
        std::vector<float> data;
        // Optional static high-resolution cycles, in the same band order.
        const float* fineSamples = nullptr;
        // Process-lifetime samples used by the engine. Fixture banks own their data.
        const float* sharedSamples {};
        std::size_t sharedSampleCount {};

        const float* sampleData() const noexcept { return sharedSamples ? sharedSamples : data.data(); }
        std::size_t sampleCount() const noexcept { return sharedSamples ? sharedSampleCount : data.size(); }
    };

    class WaveTableBank
    {
    public:
        WaveTableBank() = default;
        void loadNative(float sampleRate);

        // native points to the band selected from this shape.
        const float* fineTableFor(int shapeIndex, const float* native) const noexcept
        {
            if (!native) return nullptr;
            const auto& shape = shapes[static_cast<std::size_t>(shapeIndex)];
            if (!shape.fineSamples) return nullptr;
            return shape.fineSamples + (native - shape.sampleData()) * fineDensity;
        }

        static constexpr unsigned fineBits = 3;
        static constexpr unsigned fineDensity = 1u << fineBits;

        // shapeIndex に対応するテーブル群をセットする。
        //
        // NOTE: Synth1 では g_tableInfosPointer[shape] / g_waveTablesPointer[shape]
        // に相当するものを初期化していると考えられる。
        void setShapeTables (int shapeIndex, ShapeTables tables)
        {
            if (shapeIndex < 0)
                return;

            if (shapeIndex >= (int) shapes.size())
                shapes.resize ((std::size_t) (shapeIndex + 1));

            shapes[(std::size_t) shapeIndex] = std::move (tables);
            ++revision;
        }

        void setAliasBorderHz (float borderHz)
        {
            freqAliasBorderHz = std::max (0.0f, borderHz);
            ++revision;
        }

        uint64_t tableRevision() const noexcept { return revision; }

        // 指定した shape / freq [Hz] に対応するテーブルの生ポインタと長さを返す。
        // テーブルが存在しない場合は {nullptr, 0} を返す。
        std::pair<const float*, std::size_t> getTableFor (int shapeIndex, float freqHz) const
        {
            if (shapeIndex < 0 || shapeIndex >= (int) shapes.size())
                return { nullptr, 0 };

            const auto& shape = shapes[(std::size_t) shapeIndex];
            const auto n = shape.infos.size();
            if (n == 0 || shape.sampleCount() == 0)
                return { nullptr, 0 };

            // Synth1 の getWaveTablePointerSize 相当のロジック:
            //   - freqBorder に対して 2 分探索
            //   - 高域かつ idx>0 なら 1 つ前のテーブルを使う

            // 2分探索で freqBorder >= freqHz を満たす最小の idx を探す
            int low = 0;
            int high = (int) n - 1;

            // 境界が単調増加でない場合の保証はしないが、
            // ここでは「だいたい単調」を仮定する。
            while (low < high)
            {
                int mid = low + (high - low) / 2;
                float border = shape.infos[(std::size_t) mid].freqBorderHz;
                if (border < freqHz)
                    low = mid + 1;
                else
                    high = mid;
            }

            int idx = low;
            if (idx < 0)
                idx = 0;
            if (idx > (int) n - 1)
                idx = (int) n - 1;

            // freq が aliasBorder を超えていて、かつ idx>0 なら 1 テーブル戻す
            if (freqHz > freqAliasBorderHz && idx > 0)
                --idx;

            const auto& info = shape.infos[(std::size_t) idx];
            if (info.length == 0 || info.offset + info.length > shape.sampleCount())
                return { nullptr, 0 };

            return { shape.sampleData() + info.offset, info.length };
        }

        // A moving oscillator can keep the same waveform until it crosses
        // a table border or the native alias threshold.
        struct FrequencyBand
        {
            float lower {},upper {};
            bool contains(float hz) const noexcept { return lower<hz && hz<upper; }
        };

        // Win64 shape-3 selector (RVA 0x3cad0). Search first strictly greater
        // border, then step back only below the fixed 1575 Hz alias boundary.
        std::pair<const float*, std::size_t> getNativeTableFor (int shapeIndex,float frequency,
            FrequencyBand* band=nullptr) const
        {
            if(band)*band={};
            if (shapeIndex < 0 || static_cast<std::size_t>(shapeIndex) >= shapes.size() || shapes[shapeIndex].infos.empty()) return {nullptr,0};
            const auto& shape = shapes[shapeIndex];
            auto upper = std::upper_bound (shape.infos.begin(),shape.infos.end(),frequency,
                [](float value,const WaveTableInfo& info) { return value < info.freqBorderHz; });
            std::size_t index = upper == shape.infos.end() ? shape.infos.size()-1
                                                         : static_cast<std::size_t> (upper-shape.infos.begin());
            constexpr float aliasBoundary=1575.0f;
            if(band && upper!=shape.infos.end())
            {
                band->lower=index ? shape.infos[index-1].freqBorderHz : 0.0f;
                band->upper=upper->freqBorderHz;
                if(frequency<=aliasBoundary)band->upper=std::min(band->upper,aliasBoundary);
                else band->lower=std::max(band->lower,aliasBoundary);
            }
            if (frequency != shape.infos[index].freqBorderHz && frequency <= aliasBoundary && index > 0) --index;
            const auto& info = shape.infos[index];
            if (info.offset+info.length > shape.sampleCount()) return {nullptr,0};
            return {shape.sampleData()+info.offset,info.length};
        }

        std::pair<const float*, std::size_t> getNativeTriangleFor (float frequency) const
        {
            return getNativeTableFor (2,frequency);
        }

        bool hasShape (int shapeIndex) const
        {
            return shapeIndex >= 0 && shapeIndex < (int) shapes.size() && ! shapes[(std::size_t) shapeIndex].infos.empty();
        }

        std::size_t getNumShapes() const noexcept { return shapes.size(); }

    private:
        std::vector<ShapeTables> shapes;
        uint64_t revision {};
        float freqAliasBorderHz = 20000.0f; // デフォルトは高めに設定しておく
    };

}
