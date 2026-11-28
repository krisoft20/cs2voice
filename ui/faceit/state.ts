export type Me = { id: string; elo: number; level: number; region: string; country: string }

export const st = { data: null as Me | null, seen: 0, moreAt: 0 }

export const hooks = {
  session: (_json: any) => {},
  changed: () => {},
}
