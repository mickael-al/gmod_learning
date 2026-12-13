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

local betweenWaves = NetProps.GetPropBool(objective, "m_bMannVsMachineBetweenWaves");
local invaderTeam = 3;
local liveRobots = 0;
local liveTanks = 0;
local liveByIcon = {};
local liveWithoutIcon = 0;

local function recordLiveIcon(entity, propertyName)
{
    if (betweenWaves)
    {
        return;
    }

    local icon = NetProps.GetPropString(entity, propertyName);
    if (icon == "")
    {
        ++liveWithoutIcon;
        return;
    }

    liveByIcon[icon] <- (icon in liveByIcon) ? liveByIcon[icon] + 1 : 1;
}

local maxClients = MaxClients();
for (local slot = 1; slot <= maxClients; ++slot)
{
    local player = PlayerInstanceFromIndex(slot);
    if (player != null && player.GetTeam() == invaderTeam && player.IsFakeClient() && player.IsAlive())
    {
        ++liveRobots;
        recordLiveIcon(player, "SendTable.m_PlayerClass.m_iszClassIcon");
    }
}

for (local tank = Entities.FindByClassname(null, "tank_boss"); tank != null;
     tank = Entities.FindByClassname(tank, "tank_boss"))
{
    if (tank.IsAlive())
    {
        ++liveTanks;
        recordLiveIcon(tank, "SendTable.m_iszClassIcon");
    }
}

local maxWaves = NetProps.GetPropInt(objective, "m_nMannVsMachineMaxWaveCount");
local waveText = currentWave.tostring();
if (maxWaves > 0)
{
    waveText += " / " + maxWaves.tostring();
}

printl(format("[MvM] Vague %s | Robots vivants : %d | Tanks vivants : %d", waveText, liveRobots, liveTanks));

local normalOrMiniboss = (1 << 0) | (1 << 3);
local supportOrMission = (1 << 1) | (1 << 2);
local remainingEnemies = 0;
local remainingByIcon = {};
local auxiliaryIcons = {};
local waveIcons = [];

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
        local icon = NetProps.GetPropStringArray(objective, namesProperty, slot);
        if (icon == "")
        {
            continue;
        }

        local classFlags = NetProps.GetPropIntArray(objective, flagsProperty, slot);
        if ((classFlags & supportOrMission) != 0)
        {
            auxiliaryIcons[icon] <- true;
            continue;
        }

        local count = NetProps.GetPropIntArray(objective, countsProperty, slot);
        if (count > 0 && (classFlags & normalOrMiniboss) != 0)
        {
            if (!(icon in remainingByIcon))
            {
                waveIcons.append(icon);
                remainingByIcon[icon] <- 0;
            }

            remainingByIcon[icon] += count;
            remainingEnemies += count;
        }
    }
}

printl(format("[MvM] Ennemis restants (HUD) : %d", remainingEnemies));
printl("[MvM] Ennemis principaux encore a apparaitre, par type :");

local hasPendingEnemies = false;
foreach (icon in waveIcons)
{
    local remaining = remainingByIcon[icon];
    local matchingLive = (icon in liveByIcon) ? liveByIcon[icon] : 0;
    local minimum = remaining - matchingLive - liveWithoutIcon;
    // Une icone partagee rend incertaine la part des vivants qui releve du soutien ou des missions.
    local maximum = (icon in auxiliaryIcons) ? remaining : remaining - matchingLive;
    minimum = (minimum > 0) ? minimum : 0;
    maximum = (maximum > 0) ? maximum : 0;
    if (maximum == 0)
    {
        continue;
    }

    hasPendingEnemies = true;
    if (minimum == maximum)
    {
        printl(format("  %d x %s", maximum, icon));
    }
    else
    {
        printl(format("  %d a %d x %s (estimation)", minimum, maximum, icon));
    }
}

if (!hasPendingEnemies)
{
    printl("  Aucun.");
}
