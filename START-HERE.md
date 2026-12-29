# Ξεκινήστε εδώ

    ./start.sh

Την πρώτη φορά εγκαθιστά ό,τι λείπει (ρωτάει πρώτα), κατεβάζει το μοντέλο (~22 MB), χτίζει το `os.iso` και ανοίγει
το Orama OS στο QEMU. Το μοντέλο τρέχει μέσα στο Orama OS. Περιμένετε το μήνυμα "The assistant is ready".

Στο Assistant:
- Φράσεις σε αγγλικά ή greeklish, π.χ. `ftiakse fakelo /home/demo kai deixe ta arxeia sto /home`
- Στο Studio πατήστε **Ask**, γράψτε τη φράση και μετά **Run**
- Γράψτε εργασία στα αγγλικά, π.χ. `create folder /home/projects/acme and write a status report`
- Γράψτε **demo** + Enter για live productivity demo (σοβαρό work loop: requirements, budget, status, meeting notes)
- Γράψτε **auto** + Enter για autonomous mode (χωρίς επιβεβαίωση)
- **Esc** σταματά demo / ενέργειες

Typing και mouse είναι human-paced ώστε να φαίνεται πραγματικός agent στην οθόνη.

Για πραγματικό PC (η `dd` σβήνει ολόκληρο το USB, ελέγξτε το όνομα με `lsblk`):

    sudo dd if=os.iso of=/dev/sdX bs=4M status=progress && sync
