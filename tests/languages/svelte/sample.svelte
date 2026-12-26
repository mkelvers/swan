<script lang="ts">
    import Item from "./Item.svelte";

    let { items = [], open = false }: { items: string[]; open: boolean } = $props();
</script>

<!-- It shows every item. -->
<main class="list {open ? 'open' : ''}">
    {#if open}
        <h1>Items &amp; more</h1>
    {:else}
        <button onclick={() => (open = true)} disabled>Open</button>
    {/if}

    {#each items as item, i (item)}
        <Item name={item} number={i} />
    {/each}

    {@html "<b>bold</b>"}
</main>

<style>
    main {
        color: red;
    }
</style>
