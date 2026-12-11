const KEYS = ['open', 'getting', 'nodemo', 'copyip', 'copied'] as const
type Key = typeof KEYS[number]

const TEXT: Record<string, string[]> = {
  en: ['Open in cs2voice', 'Downloading demo', 'No demo yet', 'Copy IP', 'Copied'],
  pl: ['Otwórz w cs2voice', 'Pobieranie dema', 'Demo jeszcze niegotowe', 'Kopiuj IP', 'Skopiowano'],
  de: ['In cs2voice öffnen', 'Demo wird geladen', 'Noch keine Demo', 'IP kopieren', 'Kopiert'],
  ru: ['Открыть в cs2voice', 'Демо загружается', 'Демо ещё нет', 'Копировать IP', 'Скопировано'],
  uk: ['Відкрити в cs2voice', 'Демо завантажується', 'Демо ще немає', 'Копіювати IP', 'Скопійовано'],
  pt: ['Abrir no cs2voice', 'Baixando a demo', 'Demo ainda não disponível', 'Copiar IP', 'Copiado'],
  es: ['Abrir en cs2voice', 'Descargando la demo', 'Aún no hay demo', 'Copiar IP', 'Copiado'],
  fr: ['Ouvrir dans cs2voice', 'Téléchargement de la démo', 'Pas encore de démo', 'Copier l’IP', 'Copié'],
  tr: ['cs2voice ile aç', 'Demo indiriliyor', 'Demo henüz yok', 'IP kopyala', 'Kopyalandı'],
  zh: ['在 cs2voice 中打开', '正在下载录像', '还没有录像', '复制 IP', '已复制'],
}

const pageLang = (location.pathname.match(/^\/([a-z]{2})(?:\/|$)/) || [])[1] || ''
const appLang = (window.__cs2vLang || '').slice(0, 2)
const LANG = TEXT[pageLang] ? pageLang : TEXT[appLang] ? appLang : 'en'

export const tr = (key: Key) => (TEXT[LANG] || TEXT.en)[KEYS.indexOf(key)]
