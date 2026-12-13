#ifndef GMOD_LEARNING_MVM_WAVE_STATUS_H
#define GMOD_LEARNING_MVM_WAVE_STATUS_H

namespace mvm
{
    constexpr int max_groups = 24;
    constexpr int max_icon_length = 64;
    constexpr char read_status_export[] = "GmodLearningReadMvmWaveStatusV1";

    struct wave_group
    {
        char icon[max_icon_length];
        int pending;
    };

    struct wave_status
    {
        int wave;
        int max_wave;
        int live_robots;
        int live_tanks;
        int group_count;
        wave_group groups[max_groups];
    };

    using read_status_fn = bool (*)(wave_status* status, unsigned int size);
}

#endif // !GMOD_LEARNING_MVM_WAVE_STATUS_H
