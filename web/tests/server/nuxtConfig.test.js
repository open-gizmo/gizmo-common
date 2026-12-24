import { describe, expect, it } from 'vitest';

// The Nuxt global the config is written with (only called when the config loads, so it can be set before importing it)
globalThis.defineNuxtConfig = config => config;

// Load the config of the layer after the global
const { default: config } = await import('../../nuxt.config.ts');

// Pages of the static build
describe('nitro:config hook', () => {
    // The Italian pages were missing from the firmware: the device answered "not found" when one was reloaded or bookmarked
    it('prerenders every page in every language', () => {
        const nitroConfig = { prerender: { crawlLinks: false, routes: ['/', '/camera', '/wifi', '/404.html'] } };
        config.hooks['nitro:config'](nitroConfig);
        expect(nitroConfig.prerender.routes).toEqual(['/', '/camera', '/wifi', '/404.html', '/it', '/it/camera', '/it/wifi']);
        expect(nitroConfig.prerender.crawlLinks).toBe(false);
    });

    // An app can already list a translated page by itself
    it('lists every page once', () => {
        const nitroConfig = { prerender: { routes: ['/wifi', '/it/wifi'] } };
        config.hooks['nitro:config'](nitroConfig);
        expect(nitroConfig.prerender.routes.filter(route => route === '/it/wifi')).toHaveLength(1);
    });
});