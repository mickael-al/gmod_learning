// Installation : tf/custom/gmod_learning/scripts/vscripts/mvm_wave_status.nut
// Dans la console d'une partie MvM locale : script_execute mvm_wave_status
// Relancer la commande pour obtenir un nouveau releve.

local objective = Entities.FindByClassname(null, "tf_objective_resource");
if (objective == null)
{
    printl("[MvM] Ressource d'objectif introuvable.");
    return;
}

local currentWave = NetProps.GetPropInt(objective, "m_nMannVsMachineWaveCount");
if (currentWave <= 0)
{
    printl("[MvM] Aucune vague initialisee.");
    return;
}

local maxWaves = NetProps.GetPropInt(objective, "m_nMannVsMachineMaxWaveCount");
local normalOrMiniboss = (1 << 0) | (1 << 3);
local supportOrMission = (1 << 1) | (1 << 2);
local remainingEnemies = 0;
local remainingStandardTanks = 0;

// Valve expose les classes de la vague dans deux groupes de tableaux.
foreach (suffix in ["", "2"])
{
    // Le cache NetProps concatene le nom et l'indice sans separateur.
    local propertySource = (suffix == "") ? "DataMap." : "SendTable.";
    local countsProperty = propertySource + "m_nMannVsMachineWaveClassCounts" + suffix;
    local flagsProperty = propertySource + "m_nMannVsMachineWaveClassFlags" + suffix;
    local namesProperty = propertySource + "m_iszMannVsMachineWaveClassNames" + suffix;
    local classCount = NetProps.GetPropArraySize(objective, countsProperty);
    if (classCount <= 0 || NetProps.GetPropArraySize(objective, flagsProperty) != classCount ||
        NetProps.GetPropArraySize(objective, namesProperty) != classCount)
    {
        printl("[MvM] Tableaux des classes de vague indisponibles.");
        return;
    }

    for (local slot = 0; slot < classCount; ++slot)
    {
        local remainingForClass = NetProps.GetPropIntArray(objective, countsProperty, slot);
        if (remainingForClass <= 0)
        {
            continue;
        }

        local classFlags = NetProps.GetPropIntArray(objective, flagsProperty, slot);
        if ((classFlags & supportOrMission) != 0 || (classFlags & normalOrMiniboss) == 0)
        {
            continue;
        }

        local classIcon = NetProps.GetPropStringArray(objective, namesProperty, slot);
        if (classIcon == "")
        {
            continue;
        }

        remainingEnemies += remainingForClass;
        // Une mission personnalisee peut donner une autre icone a ses tanks.
        if (classIcon == "tank")
        {
            remainingStandardTanks += remainingForClass;
        }
    }
}

local waveText = currentWave.tostring();
if (maxWaves > 0)
{
    waveText += " / " + maxWaves.tostring();
}

printl(format("[MvM] Vague %s | Ennemis HUD : %d | Robots (hors icone tank) : %d | Tanks standard : %d",
    waveText, remainingEnemies, remainingEnemies - remainingStandardTanks, remainingStandardTanks));
