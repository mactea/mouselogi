import { common, wantAgent } from '@kit.AbilityKit'
import { backgroundTaskManager } from '@kit.BackgroundTasksKit'
import { hilog } from '@kit.PerformanceAnalysisKit'

let running = false

// Keeps the Bluetooth mouse link alive while the window is minimized.
export async function keepRunning(context: common.UIAbilityContext, on: boolean): Promise<void> {
  if (on === running) return
  running = on
  try {
    if (!on) {
      await backgroundTaskManager.stopBackgroundRunning(context)
      return
    }
    const agent = await wantAgent.getWantAgent({
      wants: [{ bundleName: context.abilityInfo.bundleName, abilityName: context.abilityInfo.name }],
      actionType: wantAgent.OperationType.START_ABILITY,
      requestCode: 0,
      actionFlags: [wantAgent.WantAgentFlags.UPDATE_PRESENT_FLAG]
    })
    await backgroundTaskManager.startBackgroundRunning(context,
      backgroundTaskManager.BackgroundMode.BLUETOOTH_INTERACTION, agent)
  } catch (e) {
    running = !on
    hilog.warn(0x4D4C, 'MouseLogiLink', 'background task: %{public}s', (e as Error).message)
  }
}
