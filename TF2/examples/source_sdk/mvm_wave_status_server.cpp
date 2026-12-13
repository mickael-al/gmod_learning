#include "cbase.h"
#include "igamesystem.h"
#include "mvm_wave_status.h"
#include "player_vs_environment/tf_population_manager.h"
#include "player_vs_environment/tf_populators.h"
#include "player_vs_environment/tf_tank_boss.h"
#include "tf_gamerules.h"
#include "tf_objective_resource.h"
#include "tf_player.h"
#include "tier0/threadtools.h"

#include "tier0/memdbgon.h"

namespace
{
    CThreadFastMutex statusMutex;
    mvm::wave_status publishedStatus{};

    void PublishStatus(const mvm::wave_status& status)
    {
        AUTO_LOCK(statusMutex);
        publishedStatus = status;
    }

    void AddPending(mvm::wave_status& status, const char* icon, int count)
    {
        for (int group = 0; group < status.group_count; ++group)
        {
            if (V_strcmp(status.groups[group].icon, icon) == 0)
            {
                status.groups[group].pending += count;
                return;
            }
        }

        mvm::wave_group& group = status.groups[status.group_count++];
        V_strncpy(group.icon, icon, sizeof(group.icon));
        group.pending = count;
    }

    void SubtractSpawned(mvm::wave_status& status, const char* icon)
    {
        for (int group = 0; group < status.group_count; ++group)
        {
            mvm::wave_group& entry = status.groups[group];
            if (V_strcmp(entry.icon, icon) == 0 && entry.pending > 0)
            {
                --entry.pending;
                return;
            }
        }
    }

    mvm::wave_status BuildStatus()
    {
        mvm::wave_status status{};
        if (engine->IsDedicatedServer() || !TFGameRules() || !TFGameRules()->IsMannVsMachineMode() ||
            !g_pPopulationManager || !TFObjectiveResource())
        {
            return status;
        }

        const CWave* wave = g_pPopulationManager->GetCurrentWave();
        CTFObjectiveResource* objective = TFObjectiveResource();
        if (!wave || objective->GetMannVsMachineWaveCount() <= 0)
        {
            return status;
        }

        static_assert(mvm::max_groups == MVM_CLASS_TYPES_PER_WAVE_MAX_NEW, "Wave group capacity mismatch");
        status.wave = objective->GetMannVsMachineWaveCount();
        status.max_wave = objective->GetMannVsMachineMaxWaveCount();

        for (int slot = 0; slot < wave->GetNumClassTypes() && slot < mvm::max_groups; ++slot)
        {
            const unsigned int flags = wave->GetClassFlags(slot);
            const int remaining = objective->GetMannVsMachineWaveClassCount(slot);
            const char* icon = STRING(wave->GetClassIconName(slot));
            if (remaining > 0 && icon[0] != '\0' &&
                (flags & (MVM_CLASS_FLAG_SUPPORT | MVM_CLASS_FLAG_MISSION)) == 0 &&
                (flags & (MVM_CLASS_FLAG_NORMAL | MVM_CLASS_FLAG_MINIBOSS)) != 0)
            {
                AddPending(status, icon, remaining);
            }
        }

        const bool betweenWaves = TFGameRules()->InSetup() || objective->GetMannVsMachineIsBetweenWaves();
        CUtlVector<CTFPlayer*> bots;
        CPopulationManager::CollectMvMBots(&bots);
        FOR_EACH_VEC(bots, index)
        {
            CTFPlayer* bot = bots[index];
            if (bot->GetTeamNumber() != TF_TEAM_PVE_INVADERS || !bot->IsAlive())
            {
                continue;
            }

            ++status.live_robots;
            const CWaveSpawnPopulator* group = bot->GetWaveSpawnPopulator();
            if (!betweenWaves && group && !group->IsSupportWave() && !bot->IsMissionEnemy())
            {
                SubtractSpawned(status, STRING(bot->GetPlayerClass()->GetClassIconName()));
            }
        }

        for (CBaseEntity* entity = gEntList.FindEntityByClassname(nullptr, "tank_boss"); entity;
             entity = gEntList.FindEntityByClassname(entity, "tank_boss"))
        {
            CTFTankBoss* tank = static_cast<CTFTankBoss*>(entity);
            if (tank->IsAlive())
            {
                ++status.live_tanks;
            }

            // Le HUD retire le tank au moment ou l'entite est supprimee.
            if (!betweenWaves)
            {
                SubtractSpawned(status, STRING(tank->GetClassIconName()));
            }
        }

        int activeGroups = 0;
        for (int group = 0; group < status.group_count; ++group)
        {
            if (status.groups[group].pending > 0)
            {
                status.groups[activeGroups++] = status.groups[group];
            }
        }

        status.group_count = activeGroups;
        return status;
    }

    class MvmWaveStatusSystem : public CAutoGameSystemPerFrame
    {
    public:
        MvmWaveStatusSystem() : CAutoGameSystemPerFrame("GmodLearningMvmWaveStatus") {}

        void FrameUpdatePostEntityThink() override
        {
            if (gpGlobals->realtime >= nextUpdateTime)
            {
                nextUpdateTime = gpGlobals->realtime + 0.25f;
                PublishStatus(BuildStatus());
            }
        }

        void LevelShutdownPreEntity() override
        {
            nextUpdateTime = 0.0f;
            PublishStatus(mvm::wave_status{});
        }

    private:
        float nextUpdateTime = 0.0f;
    };

    MvmWaveStatusSystem mvmWaveStatusSystem;
}

#ifdef _WIN32
#define MVM_STATUS_EXPORT __declspec(dllexport)
#else
#define MVM_STATUS_EXPORT __attribute__((visibility("default")))
#endif

extern "C" MVM_STATUS_EXPORT bool GmodLearningReadMvmWaveStatusV1(mvm::wave_status* status, unsigned int size)
{
    if (!status || size != sizeof(*status))
    {
        return false;
    }

    AUTO_LOCK(statusMutex);
    *status = publishedStatus;
    return status->wave > 0;
}
