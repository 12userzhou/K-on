import common from '@ohos.app.ability.common';
import wantAgent from '@ohos.app.ability.wantAgent';
import backgroundTaskManager from '@ohos.resourceschedule.backgroundTaskManager';
import avSession from '@ohos.multimedia.avsession';
import hilog from '@ohos.hilog';

// Serialize start/stop across rapid pauses and track changes. Never start a
// continuous task simply because the user opened or backgrounded the app.
export class Playback {
  private session?: avSession.AVSession;
  private running: boolean = false;
  private pending: Promise<void> = Promise.resolve();
  private generation: number = 0;
  private closed: boolean = false;

  update(context: common.UIAbilityContext, state: string, title: string,
         command: (action: string) => void): void {
    if (this.closed) return;
    const generation = ++this.generation;
    this.pending = this.pending.then(async () => {
      if (generation !== this.generation) return;
      if (state === 'Buffering') {
        if (this.session) {
          await this.session.setAVPlaybackState({ state: avSession.PlaybackState.PLAYBACK_STATE_BUFFERING });
        }
        return;
      }
      if (state !== 'Playing') {
        await this.stop(context, state !== 'Paused');
        return;
      }
      if (!this.session) {
        const session = await avSession.createAVSession(context, 'K-on', 'audio');

        session.on('play', () => command('play'));
        session.on('pause', () => command('pause'));
        session.on('stop', () => command('stop'));
        session.on('playNext', () => command('next'));
        session.on('playPrevious', () => command('previous'));
        try {
          await session.activate();
          this.session = session;
        } catch (error) {
          await session.destroy();
          throw new Error('Media session activation failed');
        }
      }
      await this.session.setAVMetadata({ assetId: String(generation), title: title });
      await this.session.setAVPlaybackState({ state: avSession.PlaybackState.PLAYBACK_STATE_PLAY });
      if (!this.running && generation === this.generation) {
        const want = await wantAgent.getWantAgent({
          wants: [{ bundleName: context.abilityInfo.bundleName, abilityName: context.abilityInfo.name }],
          operationType: wantAgent.OperationType.START_ABILITY,
          requestCode: 1,
          wantAgentFlags: [wantAgent.WantAgentFlags.UPDATE_PRESENT_FLAG]
        });
        if (generation !== this.generation) return;
        await backgroundTaskManager.startBackgroundRunning(context,
          backgroundTaskManager.BackgroundMode.AUDIO_PLAYBACK, want);
        this.running = true;
      }
    }).catch(() => {
      hilog.warn(0x0000, 'Qingyin', 'Playback task unavailable');
    });
  }

  private async stop(context: common.UIAbilityContext, release: boolean): Promise<void> {
    try {
      if (this.running) {
        await backgroundTaskManager.stopBackgroundRunning(context);
        this.running = false;
      }
    } finally {
      if (this.session) {
        if (release) {
          await this.session.destroy();
          this.session = undefined;
        } else {
          await this.session.setAVPlaybackState({ state: avSession.PlaybackState.PLAYBACK_STATE_PAUSE });
        }
      }
    }
  }

  close(context: common.UIAbilityContext): Promise<void> {
    if (this.closed) return this.pending;
    this.closed = true;
    this.generation++;
    this.pending = this.pending.then(() => this.stop(context, true)).catch(() => {
      hilog.warn(0x0000, 'Qingyin', 'Playback task cleanup failed');
    });
    return this.pending;
  }
}
