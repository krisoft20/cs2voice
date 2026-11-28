import { num } from './text'

export type Band = [level: number, low: number, high: number]

export const BANDS: Band[] = [[1, 100, 500], [2, 501, 750], [3, 751, 900], [4, 901, 1050], [5, 1051, 1200], [6, 1201, 1350], [7, 1351, 1530], [8, 1531, 1750], [9, 1751, 2000], [10, 2001, Infinity]]
export const band = (elo: number) => BANDS.find(b => elo >= b[1] && elo <= b[2]) || BANDS[0]

const LEVEL = (l: number) => l <= 1 ? 'var(--f-palette-gray-0, #f1f1f1)'
  : l <= 3 ? 'var(--f-palette-activeGreen-50, #05ff00)'
  : l <= 7 ? 'var(--f-palette-amber-50, #ffc700)'
  : l <= 9 ? 'var(--f-palette-orange-50, #ff4b00)'
  : 'var(--f-palette-heatedOrange-50, #ef0000)'

const ARC = 'M 6.5,18.4 A 8.4,8.4 0 1 1 17.5,18.4'
export const skill = (level: number, size: number) => `<svg class="skill" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" aria-hidden="true">
    <circle r="12" cx="12" cy="12" fill="var(--f-palette-gray-90, #121212)"/>
    <path d="${ARC}" stroke="var(--f-palette-gray-80, #1d1d1d)" stroke-width="2.4"/>
    <path d="${ARC}" stroke="${LEVEL(level)}" stroke-width="2.4" pathLength="10" stroke-dasharray="10.1 10000" stroke-dashoffset="${(10 - 0.99 * level).toFixed(2)}"/>
    <text x="50%" y="49%" text-anchor="middle" dominant-baseline="central" fill="var(--f-palette-gray-0, #f1f1f1)"
      font-family="var(--font-geist, Geist, system-ui, sans-serif)" font-size="8" font-weight="700" letter-spacing=".16">${level}</text>
  </svg>`

export const trend = (d: number) => `<span class="trend ${d >= 0 ? 'up' : 'down'}"><svg width="12" height="12" viewBox="0 0 24 24" aria-hidden="true"${d >= 0 ? '' : ' style="transform:rotate(180deg)"'}>
    <path d="M6.5 10.5v3L11 9v10h2V9l4.5 4.5v-3L12 5l-5.5 5.5Z" fill="currentColor"/></svg>${num(Math.abs(d))}</span>`

export const streak = (n: number, win: boolean) => `<span class="streak ${win ? 'up' : 'down'}"><i>${n}</i><svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"${win ? '' : ' style="transform:rotate(180deg)"'}>
    <path d="m17 11-5-5-5 5"/><path d="m17 18-5-5-5 5"/></svg></span>`

export const CLOSE = '<svg width="24" height="24" viewBox="0 0 24 24" aria-hidden="true"><path d="M19 6.41L17.59 5 12 10.59 6.41 5 5 6.41 10.59 12 5 17.59 6.41 19 12 13.41 17.59 19 19 17.59 13.41 12 19 6.41z" fill="currentColor"/></svg>'

export const FIGHT = '<svg width="16" height="16" viewBox="0 0 24 24" aria-hidden="true"><path fill-rule="evenodd" clip-rule="evenodd" fill="currentColor" d="M20.964 19a.4.4 0 0 1 .036.166V21h-1.834a.4.4 0 0 1-.283-.117L17 19l-.883.883a.4.4 0 0 1-.283.117h-1.668a.4.4 0 0 1-.283-.117L13 19l1-1L3.117 7.117A.4.4 0 0 1 3 6.834V3h3.834a.4.4 0 0 1 .283.117L18 14l1-1 .883.883a.401.401 0 0 1 .117.283v1.668a.4.4 0 0 1-.117.283L19 17l1.883 1.883a.401.401 0 0 1 .081.117Zm-3.792-3L16 17.172l-11-11V5h1.172l11 11Z"/><path fill="currentColor" d="M10.586 17.414 10 18l1 1-.883.883a.4.4 0 0 1-.283.117H8.166a.4.4 0 0 1-.283-.117L7 19l-1.883 1.883a.401.401 0 0 1-.283.117H3v-1.834a.4.4 0 0 1 .117-.283L5 17l-.883-.883A.4.4 0 0 1 4 15.834v-1.668a.4.4 0 0 1 .117-.283L5 13l1 1 .586-.586L8 14.828 6.828 16 8 17.172 9.172 16l1.414 1.414ZM16 9.172l3-3V5h-1.172l-3 3-1.414-1.414 3.469-3.469A.4.4 0 0 1 17.166 3H21v3.834a.4.4 0 0 1-.117.283l-3.469 3.469L16 9.172Z"/></svg>'
export const DUO = '<svg width="16" height="16" viewBox="0 0 24 24" aria-hidden="true"><path fill-rule="evenodd" clip-rule="evenodd" fill="currentColor" d="M13.883 4.883a.4.4 0 0 1 .117.283v3.668a.4.4 0 0 1-.117.283l-1.766 1.766a.4.4 0 0 1-.283.117H8.166a.4.4 0 0 1-.283-.117L6.117 9.117A.4.4 0 0 1 6 8.834V5.166a.4.4 0 0 1 .117-.283l1.766-1.766A.4.4 0 0 1 8.166 3h3.668a.4.4 0 0 1 .283.117l1.766 1.766ZM11.172 5l.828.828v2.344L11.172 9H8.828L8 8.172V5.828L8.828 5h2.344ZM16.883 14.883a.4.4 0 0 1 .117.283V21H3v-5.834a.4.4 0 0 1 .117-.283l1.766-1.766A.4.4 0 0 1 5.166 13h9.668a.4.4 0 0 1 .283.117l1.766 1.766ZM5 19v-3.172L5.828 15h8.344l.828.828V19H5Z"/><path fill="currentColor" d="M16 8.834a2.4 2.4 0 0 1-.703 1.697l-.469.469h1.006a.4.4 0 0 0 .283-.117l1.766-1.766A.4.4 0 0 0 18 8.834V5.166a.4.4 0 0 0-.117-.283l-1.766-1.766A.4.4 0 0 0 15.834 3h-1.006l.469.469A2.4 2.4 0 0 1 16 5.166v3.668ZM17.828 13h1.006a.4.4 0 0 1 .283.117l1.766 1.766a.4.4 0 0 1 .117.283V21h-2v-5.834a2.4 2.4 0 0 0-.703-1.697L17.828 13Z"/></svg>'
