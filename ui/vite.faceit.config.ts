import { defineConfig } from 'vite'

export default defineConfig({
  publicDir: false,
  build: {
    outDir: 'dist',
    emptyOutDir: false,
    minify: false,
    target: 'es2022',
    lib: { entry: 'faceit/main.ts', formats: ['iife'], name: 'cs2vFaceit', fileName: () => 'faceit.js' },
  },
})
