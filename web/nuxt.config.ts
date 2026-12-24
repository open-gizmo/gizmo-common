// Languages of the pages (the ones of the default language have no prefix in their address)
const defaultLocale = 'en';
const locales = [
    { code: 'en', name: 'English', language: 'en-US', iso: 'en-US', file: 'en.json' },
    { code: 'it', name: 'Italiano', language: 'it-IT', iso: 'it-IT', file: 'it.json' }
];

// Nuxt layer shared by the OpenGizmo web apps: the Wi-Fi pages, the device card, the dashboard layout and the mock device routes
export default defineNuxtConfig({
    // Same source folder as the apps
    srcDir: 'app/',

    // The apps are served by the device, so there is no server rendering
    ssr: false,

    // Address of the device while developing (empty means the same origin, served by the mock routes of Nitro)
    runtimeConfig: {
        public: {
            espBaseUrl: ''
        }
    },

    // Modules the layer's components need (the app has them too, as peer dependencies)
    modules: [
        '@brumaombra/ui-vintage',
        '@nuxtjs/i18n'
    ],

    // Languages of the layer: its strings live under the "gizmo" key, and are merged with the ones of the app
    i18n: {
        defaultLocale,
        langDir: 'locales',
        detectBrowserLanguage: false,
        locales
    },

    vite: {
        // One copy of these packages, the one of the app (a layer linked from a folder, like in a local development setup, has its own node_modules)
        resolve: {
            dedupe: [
                '@brumaombra/ui-vintage',
                '@hugeicons/vue',
                'reka-ui',
                'vue',
                'vue-i18n',
                'vue-router'
            ]
        },
        optimizeDeps: {
            include: [
                '@brumaombra/ui-vintage',
                '@hugeicons/vue'
            ]
        }
    },

    // The pages of the layer have to be in the static build
    nitro: {
        prerender: {
            routes: [
                '/wifi',
                '/ap-setup'
            ]
        }
    },

    // Put the pages of the app and of the layer in the static build in every language too (/it/wifi): the device answers "not found" to a page that isn't there, for example when it is reloaded or bookmarked
    hooks: {
        'nitro:config'(nitroConfig) {
            const routes = nitroConfig.prerender?.routes || [];
            const pages = routes.filter(route => !route.includes('.')); // Files like /404.html have one copy
            const translatedPages = locales
                .filter(({ code }) => code !== defaultLocale)
                .flatMap(({ code }) => pages.map(page => `/${code}${page === '/' ? '' : page}`));

            // Prerender both
            nitroConfig.prerender = { ...nitroConfig.prerender, routes: [...new Set([...routes, ...translatedPages])] };
        }
    },

    devtools: {
        enabled: false
    },

    compatibilityDate: '2026-06-18'
});
