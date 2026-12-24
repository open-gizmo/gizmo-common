// Tell the browser the language of the page (screen readers pick their voice from it, and browsers stop offering a translation)
export default defineNuxtPlugin(nuxtApp => {
    const { locale } = nuxtApp.$i18n;
    useHead({ htmlAttrs: { lang: () => locale.value } });
});