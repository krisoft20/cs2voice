import { useEffect, useState, type ReactNode } from 'react'
import { send } from './bridge'
import { useUi } from './common'
import { plural } from './i18n'
import { CheckIcon, ClipIcon, LockIcon, TrackIcon, VideoIcon } from './icons'

type Sizes = { results: { matches: number; bytes: number }; clips: { files: number; bytes: number }; replays: { matches: number; bytes: number } }

export type BackupMsg = {
  type: 'backup'
  state: 'sizes' | 'working' | 'progress' | 'exported' | 'locked' | 'ready' | 'bad' | 'failed' | 'imported' | 'idle'
  sizes?: Sizes
  what?: 'export' | 'open' | 'import'
  done?: number
  total?: number
  path?: string
  bytes?: number
  hint?: string
  err?: string
  restart?: boolean
  manifest?: { app: string; created: number; matches: number; clips: number; clip_bytes: number; replays: number; replay_bytes: number; bytes: number }
}

type T = ReturnType<typeof useUi>['t']

const MIN_PASSWORD = 4

const size = (bytes: number, lang: string) => {
  const mb = bytes / (1024 * 1024)
  if (mb < 0.1) return `${Math.round(bytes / 1024).toLocaleString(lang)} KB`
  if (mb >= 1024) return `${(mb / 1024).toLocaleString(lang, { maximumFractionDigits: 1 })} GB`
  return `${mb.toLocaleString(lang, { maximumFractionDigits: 1 })} MB`
}

const matches = (t: T, n: number) => plural(t, n, 'backupMatchesOne', 'backupMatchesFew', 'backupMatchesMany')
const clipCount = (t: T, n: number) => plural(t, n, 'backupClipsOne', 'backupClipsFew', 'backupClipsMany')

const errorText = (t: T, err = '') => {
  if (err === 'not a backup') return t('backupNotBackup')
  if (err === 'made by a newer cs2voice') return t('backupNewer')
  if (err === 'wrong password') return t('backupWrong')
  if (err === 'damaged' || err === 'cant read the file') return t('backupDamaged')
  if (err === 'encryption is not available') return t('backupErrCrypto')
  if (err === 'cant restart') return t('backupErrRestart')
  if (err.startsWith('cant read ')) return t('backupErrRead', { name: err.slice(10) })
  if (err.startsWith('cant write ') && err !== 'cant write the backup file') return t('backupErrUnpack', { name: err.slice(11) })
  return t('backupErrWrite')
}

const busyOf = (msg: BackupMsg | null) => msg?.state === 'working' || msg?.state === 'progress'

export function BackupSettings(props: { msg: BackupMsg | null }) {
  const { t } = useUi()
  const { msg } = props
  const [open, setOpen] = useState<'export' | 'import' | null>(null)

  useEffect(() => {
    if (msg && ['locked', 'ready', 'bad'].includes(msg.state) && open !== 'export') setOpen('import')
    if (msg?.state === 'imported' && msg.restart) send({ type: 'backup_restart' })
  }, [msg])

  return (
    <section className="setting">
      <div className="setting-head">
        <h2>{t('backupTitle')}</h2>
        <p>{t('backupText')}</p>
      </div>
      <div className="bk-actions">
        <button className="bk-go" disabled={busyOf(msg)} onClick={() => setOpen('export')}>
          {t('backupExport')}
        </button>
        <button className="bk-btn" disabled={busyOf(msg)} onClick={() => send({ type: 'backup_import' })}>
          {t('backupImport')}
        </button>
      </div>
      {open === 'export' && <ExportSheet msg={msg} onClose={() => setOpen(null)} />}
      {open === 'import' && <ImportSheet msg={msg} onClose={() => setOpen(null)} />}
    </section>
  )
}

function Sheet(props: { title: string; sub?: string; busy: boolean; onClose: () => void; children: ReactNode }) {
  const { busy, onClose } = props
  useEffect(() => {
    const key = (e: KeyboardEvent) => e.key === 'Escape' && !busy && onClose()
    window.addEventListener('keydown', key)
    return () => window.removeEventListener('keydown', key)
  })
  return (
    <div className="modal bk-modal" onMouseDown={() => !busy && onClose()}>
      <div className="bk-sheet" onMouseDown={e => e.stopPropagation()} role="dialog" aria-label={props.title}>
        <header className="bk-head">
          <h2>{props.title}</h2>
          {props.sub && <p>{props.sub}</p>}
        </header>
        {props.children}
      </div>
    </div>
  )
}

function Tile(props: { icon: () => ReactNode; name: string; value: string; caption: string; on: boolean; locked?: boolean; onToggle?: () => void }) {
  const { icon: Icon, name, value, caption, on, locked, onToggle } = props
  return (
    <button className={`bk-tile${on ? ' on' : ''}${locked ? ' locked' : ''}`} role="checkbox" aria-checked={on} aria-disabled={locked} onClick={() => !locked && onToggle?.()}>
      <span className="bk-tile-top">
        <Icon />
        <span className="bk-tick">{on && <CheckIcon />}</span>
      </span>
      <span className="bk-tile-name">{name}</span>
      <span className="bk-tile-size">{value}</span>
      <span className="bk-tile-cap">{caption}</span>
    </button>
  )
}

function Progress(props: { msg: BackupMsg | null; onCancel?: () => void }) {
  const { t } = useUi()
  const { msg } = props
  const pct = msg?.total ? Math.floor(((msg.done ?? 0) * 100) / msg.total) : 0
  const opening = msg?.what === 'open'
  return (
    <footer className="bk-foot bk-progress" role="status">
      <div className="bk-progress-line">
        <span>{opening ? t('backupOpening') : t(msg?.what === 'import' ? 'backupImporting' : 'backupExporting', { pct })}</span>
      </div>
      <span className="bk-bar">
        <span style={{ width: opening ? '100%' : `${pct}%` }} className={opening ? 'busy' : ''} />
      </span>
      {props.onCancel && (
        <div className="bk-buttons">
          <button className="bk-btn" onClick={props.onCancel}>
            {t('backupCancel')}
          </button>
        </div>
      )}
    </footer>
  )
}

function ExportSheet(props: { msg: BackupMsg | null; onClose: () => void }) {
  const { t, lang } = useUi()
  const { msg, onClose } = props
  const [clips, setClips] = useState(false)
  const [replays, setReplays] = useState(false)
  const [protect, setProtect] = useState(false)
  const [password, setPassword] = useState('')
  const [hint, setHint] = useState('')
  const [sizes, setSizes] = useState<Sizes | null>(null)
  const [started, setStarted] = useState(false)
  const busy = started && busyOf(msg)
  const done = started && msg?.state === 'exported'
  const failed = started && msg?.state === 'failed'
  const tooShort = protect && password.length < MIN_PASSWORD

  useEffect(() => send({ type: 'backup_sizes' }), [])
  useEffect(() => {
    if (msg?.state === 'sizes' && msg.sizes) setSizes(msg.sizes)
  }, [msg])

  const total = (sizes?.results.bytes ?? 0) + (clips ? sizes?.clips.bytes ?? 0 : 0) + (replays ? sizes?.replays.bytes ?? 0 : 0)

  if (done && msg?.path)
    return (
      <Sheet title={t('backupSavedTitle')} sub={msg.path} busy={false} onClose={onClose}>
        <div className="bk-done">
          <span className="bk-done-mark">
            <CheckIcon />
          </span>
          <strong>{size(msg.bytes ?? 0, lang)}</strong>
        </div>
        <footer className="bk-foot">
          <span />
          <div className="bk-buttons">
            <button className="bk-btn" onClick={() => send({ type: 'reveal', path: msg.path! })}>
              {t('backupShow')}
            </button>
            <button className="bk-go" onClick={onClose} autoFocus>
              {t('backupClose')}
            </button>
          </div>
        </footer>
      </Sheet>
    )

  return (
    <Sheet title={t('backupExportTitle')} sub={t('backupText')} busy={busy} onClose={onClose}>
      <div className="bk-tiles">
        <Tile icon={TrackIcon} name={t('backupResults')} value={sizes ? size(sizes.results.bytes, lang) : ''} caption={sizes ? matches(t, sizes.results.matches) : ''} on locked />
        <Tile icon={ClipIcon} name={t('backupClips')} value={sizes ? size(sizes.clips.bytes, lang) : ''} caption={sizes ? clipCount(t, sizes.clips.files) : ''} on={clips} onToggle={() => setClips(!clips)} />
        <Tile
          icon={VideoIcon}
          name={t('backupReplays')}
          value={sizes ? size(sizes.replays.bytes, lang) : ''}
          caption={sizes ? matches(t, sizes.replays.matches) : ''}
          on={replays}
          onToggle={() => setReplays(!replays)}
        />
      </div>

      <div className={`bk-lock${protect ? ' on' : ''}`}>
        <button className="bk-switch" role="switch" aria-checked={protect} onClick={() => setProtect(!protect)}>
          <LockIcon />
          <span>{t('backupProtect')}</span>
          <span className="bk-knob" aria-hidden="true" />
        </button>
        {protect && (
          <div className="bk-fields">
            <label>
              <span>{t('backupPassword')}</span>
              <input type="text" value={password} autoFocus autoComplete="off" spellCheck={false} onChange={e => setPassword(e.target.value)} />
            </label>
            <label>
              <span>{t('backupHint')}</span>
              <input type="text" value={hint} maxLength={200} onChange={e => setHint(e.target.value)} />
            </label>
            <p className={`bk-note${password && tooShort ? ' bad' : ''}`}>{password && tooShort ? t('backupShort', { n: MIN_PASSWORD }) : t('backupPasswordNote')}</p>
          </div>
        )}
      </div>

      {failed && <p className="bk-error">{errorText(t, msg?.err)}</p>}

      {busy ? (
        <Progress msg={msg} onCancel={() => send({ type: 'backup_cancel' })} />
      ) : (
        <footer className="bk-foot">
          <div className="bk-total">
            <span>{t('backupTotal')}</span>
            <strong>{sizes ? size(total, lang) : ''}</strong>
          </div>
          <div className="bk-buttons">
            <button className="bk-btn" onClick={onClose}>
              {t('backupCancel')}
            </button>
            <button
              className="bk-go"
              disabled={tooShort}
              onClick={() => {
                setStarted(true)
                send({ type: 'backup_export', clips, replays, password: protect ? password : '', hint: protect ? hint : '' })
              }}
            >
              {t('backupExport')}
            </button>
          </div>
        </footer>
      )}
    </Sheet>
  )
}

function ImportSheet(props: { msg: BackupMsg | null; onClose: () => void }) {
  const { t, lang } = useUi()
  const { msg, onClose } = props
  const [password, setPassword] = useState('')
  const [path, setPath] = useState('')
  const [hint, setHint] = useState('')
  const [take, setTake] = useState({ results: true, clips: true, replays: true })
  const [m, setM] = useState<BackupMsg['manifest'] | null>(null)
  const busy = busyOf(msg)
  const state = msg?.state

  useEffect(() => {
    if (msg?.path) setPath(msg.path)
    if (msg?.state === 'locked') setHint(msg.hint ?? hint)
    if (msg?.state === 'ready' && msg.manifest) {
      setM(msg.manifest)
      setTake({ results: true, clips: !!msg.manifest.clips, replays: !!msg.manifest.replays })
    }
  }, [msg])

  const unlock = () => password && send({ type: 'backup_unlock', path, password })
  const date = m ? new Date(m.created * 1000).toLocaleString(lang, { dateStyle: 'medium', timeStyle: 'short' }) : ''
  const resultBytes = m ? Math.max(0, m.bytes - m.clip_bytes - m.replay_bytes) : 0
  const total = m ? (take.results ? resultBytes : 0) + (take.clips ? m.clip_bytes : 0) + (take.replays ? m.replay_bytes : 0) : 0

  return (
    <Sheet title={t('backupImportTitle')} sub={m ? t('backupFrom', { date }) : undefined} busy={busy || state === 'imported'} onClose={onClose}>
      {state === 'locked' && (
        <>
          <div className="bk-locked">
            <span className="bk-locked-mark">
              <LockIcon />
            </span>
            <div>
              <strong>{t('backupLocked')}</strong>
              {hint && <span>{t('backupHintIs', { hint })}</span>}
            </div>
          </div>
          <div className="bk-fields one">
            <label>
              <span>{t('backupPassword')}</span>
              <input type="text" value={password} autoFocus autoComplete="off" spellCheck={false} onChange={e => setPassword(e.target.value)} onKeyDown={e => e.key === 'Enter' && unlock()} />
            </label>
            {msg?.err === 'wrong password' && <p className="bk-note bad">{t('backupWrong')}</p>}
          </div>
          <footer className="bk-foot">
            <span />
            <div className="bk-buttons">
              <button className="bk-btn" onClick={onClose}>
                {t('backupCancel')}
              </button>
              <button className="bk-go" disabled={!password} onClick={unlock}>
                {t('backupUnlock')}
              </button>
            </div>
          </footer>
        </>
      )}

      {(state === 'bad' || state === 'failed') && (
        <>
          <p className="bk-error">{errorText(t, msg?.err)}</p>
          <footer className="bk-foot">
            <span />
            <div className="bk-buttons">
              <button className="bk-go" onClick={onClose} autoFocus>
                {t('backupClose')}
              </button>
            </div>
          </footer>
        </>
      )}

      {busy && <Progress msg={msg} />}

      {state === 'ready' && m && (
        <>
          <div className="bk-tiles">
            <Tile icon={TrackIcon} name={t('backupResults')} value={size(resultBytes, lang)} caption={matches(t, m.matches)} on={take.results} onToggle={() => setTake({ ...take, results: !take.results })} />
            {m.clips > 0 && (
              <Tile icon={ClipIcon} name={t('backupClips')} value={size(m.clip_bytes, lang)} caption={clipCount(t, m.clips)} on={take.clips} onToggle={() => setTake({ ...take, clips: !take.clips })} />
            )}
            {m.replays > 0 && (
              <Tile
                icon={VideoIcon}
                name={t('backupReplays')}
                value={size(m.replay_bytes, lang)}
                caption={matches(t, m.replays)}
                on={take.replays}
                onToggle={() => setTake({ ...take, replays: !take.replays })}
              />
            )}
          </div>
          <p className="bk-note">
            {take.results && t('backupReplaceNote')} {(take.clips || take.replays) && t('backupAddNote')}
          </p>
          <footer className="bk-foot">
            <div className="bk-total">
              <span>{t('backupTotal')}</span>
              <strong>{size(total, lang)}</strong>
            </div>
            <div className="bk-buttons">
              <button className="bk-btn" onClick={onClose}>
                {t('backupCancel')}
              </button>
              <button
                className="bk-go"
                disabled={!take.results && !take.clips && !take.replays}
                onClick={() => send({ type: 'backup_apply', path, password, results: take.results, clips: take.clips && m.clips > 0, replays: take.replays && m.replays > 0 })}
              >
                {t(take.results ? 'backupApplyRestart' : 'backupApply')}
              </button>
            </div>
          </footer>
        </>
      )}

      {state === 'imported' && (
        <>
          <p className="bk-note">{t(msg?.restart ? 'backupRestarting' : 'backupDone')}</p>
          {!msg?.restart && (
            <footer className="bk-foot">
              <span />
              <div className="bk-buttons">
                <button className="bk-go" onClick={onClose} autoFocus>
                  {t('backupClose')}
                </button>
              </div>
            </footer>
          )}
        </>
      )}
    </Sheet>
  )
}
