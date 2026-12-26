import { UIAbility } from '@kit.AbilityKit'
import { window } from '@kit.ArkUI'
import { mouseLink } from './MouseLink'

export default class EntryAbility extends UIAbility {
  onWindowStageCreate(stage: window.WindowStage): void {
    stage.on('windowStageEvent', (event: window.WindowStageEventType) => {
      if (event === window.WindowStageEventType.ACTIVE) AppStorage.setOrCreate('active', true)
      if (event === window.WindowStageEventType.INACTIVE) AppStorage.setOrCreate('active', false)
    })
    stage.loadContent('pages/Index')
  }
  onBackground(): void {
    AppStorage.setOrCreate('foreground', false)
  }
  onForeground(): void {
    AppStorage.setOrCreate('foreground', true)
  }
  async onDestroy(): Promise<void> {
    await mouseLink.update([])
  }
}
