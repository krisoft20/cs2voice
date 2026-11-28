import { useEffect } from 'react'
import { send } from './bridge'
import { useUi } from './common'
import type { Key } from './i18n'
import { CloseIcon, CopyIcon, FaceitIcon, PlayIcon } from './icons'
import { mapName } from './voice'

export type LiveMatch = { id: string; state: string; map: string; ip: string; port: number }

const STATE: Record<string, Key> = {
  CHECK_IN: 'liveCheckIn',
  VOTING: 'liveVoting',
  CONFIGURING: 'liveConfiguring',
  READY: 'liveReady',
  ONGOING: 'liveOngoing',
}

export function MatchPill(props: { m: LiveMatch; copied: string; onOpen: () => void }) {
  const { t } = useUi()
  const { m, copied, onOpen } = props
  const cmd = m.ip ? `connect ${m.ip}:${m.port}` : ''
  const state = STATE[m.state]
  return (
    <div className="live-pill" role="status">
      <button className="live-pill-main" onClick={onOpen}>
        <FaceitIcon size={16} />
        <span className="live-pill-text">
          <b>{m.map ? mapName(m.map, t) : t('liveMatch')}</b>
          {state && <small>{t(state)}</small>}
        </span>
      </button>
      {cmd && (
        <>
          <button className={`live-pill-btn${copied === cmd ? ' done' : ''}`} onClick={() => send({ type: 'copy', text: cmd })}>
            <CopyIcon />
            {copied === cmd ? t('copied') : t('liveCopyIp')}
          </button>
          <button className="live-pill-btn go" onClick={() => send({ type: 'faceit_join', ip: m.ip, port: m.port })}>
            <PlayIcon />
            {t('liveJoin')}
          </button>
        </>
      )}
    </div>
  )
}

export type Toast = { path: string; title: string }

export function DemoToast(props: { toast: Toast; onOpen: () => void; onClose: () => void }) {
  const { t } = useUi()
  const { toast, onOpen, onClose } = props
  useEffect(() => {
    const id = setTimeout(onClose, 12000)
    return () => clearTimeout(id)
  }, [toast.path, onClose])
  return (
    <div className="demo-toast" role="status">
      <div className="demo-toast-text">
        <b>{t('demoReady')}</b>
        {toast.title && <span>{toast.title}</span>}
      </div>
      <button className="demo-toast-open" onClick={onOpen}>
        {t('demoOpen')}
      </button>
      <button className="icon-btn" onClick={onClose} aria-label={t('close')}>
        <CloseIcon />
      </button>
    </div>
  )
}
