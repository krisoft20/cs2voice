export const SESSION = /\/api\/users\/v1\/sessions\/me/
export const ROOM = /\/cs2\/room\/([^/?#]+)/
export const START_PAGE = /^\/[a-z]{2}\/matchmaking\/?$/

export const PLAIN = 'application/json, text/plain, */*'
export const CAMEL = 'application/json+camelcase'
export const CAMEL_PATHS = /^\/api\/(flags\/v1\/eval|users\/v1\/sessions\/me|user-preferences\/|activity\/v1\/recipients\/count|status-message\/v1\/status$|friends\/v1\/users\/[^/]+\/friend-requests\/received\/count)/

export const BOOT_ANY = ['/api/flags/v1/eval', '/api/config/v1/games?filter=core,frontend', '/api/users/v1/sessions/me',
  '/api/play-preferences/v1/preferences', '/api/auth-session/v1/token', '/api/monetization/v1/memberships?showPaused=true&entityType=platform',
  '/api/activity/v1/recipients/count', '/api/campaign/v1/games', '/api/lobby/v4/recruitment', '/api/hubs/v1/configuration',
  '/api/status-message/v1/status', '/api/status-message/v1/statuses', '/api/stats/v1/stats/configuration/cs2']
export const BOOT_USER = ['/api/user-preferences/v1/user-preferences/{U}/TYPE_SELECTED_GAME', '/api/queue/v2/player/user/{U}',
  '/api/match/v1/matches/groupByState?userId={U}', '/api/shop-cart/v1/users/{U}/cart:item_count',
  '/api/hubs/v1/user/{U}/invite?limit=20&offset=0&clubs=true', '/api/hubs/v2/user/{U}/membership?limit=50&clubs=true&withPinned=true',
  '/api/sheriff/v1/offenders/{U}/record',
  '/api/lobby/v4/lobbies:searchByMember?member_id={U}&context_types=CONTEXT_TYPE_NO_CONTEXT&context_types=CONTEXT_TYPE_COMMUNITY&context_types=CONTEXT_TYPE_LEAGUE',
  '/api/lobby/v4/listings:searchByUser?user_id={U}', '/api/friends/v1/users/{U}/friend-requests/received/count',
  '/api/lobby/v4/lobbies:searchByPendingMember?member_id={U}', '/api/matchmaking-bff/v1/users/{U}/games/cs2/regions/{R}/matchmakings',
  '/api/matchmaking/v2/matchmaking?game=cs2&region={R}',
  '/api/lobby/v4/lobbies:searchPublishedLobbies?game=cs2&region={R}&context_type=CONTEXT_TYPE_NO_CONTEXT&context_type=CONTEXT_TYPE_COMMUNITY&limit=100']

export const FIELDS = {
  history: ['elo', 'elo_delta', 'i1', 'i10', 'i18', 'matchId'],
  lifetime: ['m1', 'm2'],
  rounds: ['win', 'kills', 'deaths', 'assists', 'damage', 'headshots', 'rounds_played', 'faceit_rating', 'faceit_round_swing_avg', 'elo_before', 'elo_delta', 'map'],
}

export const SEL = {
  railItem: '[class*="NavSectionItem__Wrapper"]',
  canvas: '[class*="CanvasHolder"]',
  theirPanel: '[class*="Content__StyledContentElement"]',
  theirClose: 'path[d^="M19 6.41"]',
  player: '[class*="Roster__"] [class*="ListContentPlayer__Body"]',
  nick: '[class*="Nickname__Name"]',
  names: '[class*="NamesContainer"]',
  nickBox: '[class*="NicknameContainer"]',
  endSlot: '[class*="EndSlotContainer"]',
  card: '[class*="ListContentPlayer__Background"]',
  faction: '[class*="styles__FactionInfo-"]',
  factionDetails: '[class*="styles__FactionDetails-"]',
  finished: '[class*="Finished__Container-"]',
  finishedAction: '[class*="Finished__Action-"]',
  mapCard: '[class*="styles__HolderDiv"]',
  mapName: '[class*="styles__Name"]',
  mapEnd: '[class*="EndSlot"]',
}

export const ROOM_LAYOUT = `
  html.cs2v-room [class*="MainHeader__StyledLocalNavigation-"] { min-height: 52px !important; }
  html.cs2v-room [class*="styles__HeaderWrapper-"] > [class*="styles__Container-"] { min-height: 0 !important; margin-top: 4px !important; padding-bottom: 14px !important; }
  html.cs2v-room [class*="styles__HeaderWrapper-"] [class*="styles__TopBar-"] { min-height: 0 !important; padding-top: 10px !important; padding-bottom: 6px !important; }
  html.cs2v-room [class*="styles__Grid-"] > [class*="styles__Column-"] { padding-top: 8px !important; }
  html.cs2v-room [class*="Overview__AdPlacementWrapper-"] { margin-top: 0 !important; }
  html.cs2v-room [class*="Roster__Group-"] { gap: 6px !important; }
  html.cs2v-room [class*="Roster__Group-"] [class*="styles__Holder-"] { padding-bottom: 0 !important; }
  html.cs2v-room [class*="Finished__Section-"] { margin-bottom: 16px !important; }
  html.cs2v-room [class*="Finished__StyledTextBlock-"] { padding-bottom: 0 !important; }
  html.cs2v-room [class*="Roster__"] [class*="EndSlotContainer-"] > i[class*="StyledHolder-"] { display: none !important; }
  html.cs2v-room [class*="ContextualView__Content-"] > [class*="styles__Container-"] { block-size: 100% !important; }
  html.cs2v-room [class*="styles__FactionInfo-"] { grid-auto-rows: auto !important; }
  html.cs2v-room [class*="styles__StyledFactionWinner-"] { display: none !important; }
  html.cs2v-room [data-cs2v-map] { padding-left: 96px !important; }
  html.cs2v-room [data-cs2v-map] > .startSlot { margin-left: auto !important; }
  html.cs2v-room [data-cs2v-map] > [class*="MiddleSlotWrapper"] { flex: 0 0 auto !important; margin-right: auto !important; }
  html.cs2v-room [data-cs2v-map] > .endSlot { margin-left: 96px !important; }
  html.cs2v-room [class*="RosterParty__Party"]::before { border-color: var(--f-white-low, #5d5d5d) !important; }
  html.cs2v-room [class*="RosterParty__PartyStart-"]::before { inset-block-start: 41px !important; }
  html.cs2v-room [class*="RosterParty__PartyEnd-"]::before { inset-block-end: calc(100% - 41px) !important; }
`
