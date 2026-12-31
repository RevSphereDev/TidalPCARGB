using System.Collections.ObjectModel;

namespace TidalPCARGB.Client.ViewModels;

public static class CollectionExtensions
{
    /// <summary>
    /// Makes the collection match <paramref name="wanted"/>. Items that are already there are kept,
    /// so that lists on the screen do not lose their selection.
    /// </summary>
    public static void Update<TItem, TState>(this ObservableCollection<TItem> items, IReadOnlyList<TState> wanted,
        Func<TItem, TState, bool> isSame, Func<TState, TItem> create, Action<TItem, TState> show)
    {
        for (var i = 0; i < wanted.Count; i++)
        {
            var found = i;
            while (found < items.Count && !isSame(items[found], wanted[i])) found++;

            if (found == items.Count)
            {
                var item = create(wanted[i]);
                show(item, wanted[i]);
                items.Insert(i, item);
                continue;
            }
            show(items[found], wanted[i]);
            while (found-- > i) items.RemoveAt(i); // These come later, or not at all.
        }
        while (items.Count > wanted.Count) items.RemoveAt(items.Count - 1);
    }

    public static void Update<TItem>(this ObservableCollection<TItem> items, IReadOnlyList<TItem> wanted) where TItem : class =>
        items.Update(wanted, ReferenceEquals, item => item, (_, _) => { });
}
