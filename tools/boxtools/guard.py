"""The retry of an app that the load guard refused to start: box_app_run returns
BOX_APP_REFUSED (include/box/app.h) and the apps exit with it."""
import time

REFUSED = 75


def retry(attempt, run, budget, pause, wait=lambda: 0):
    """Call attempt, which returns whether the guard refused and a value, until it is not
    refused or budget.load_budget seconds are used up by pauses of pause seconds. wait is called
    before every attempt and returns the seconds it waited. run counts "refusals" and
    "load_wait". Returns whether the last attempt was refused and its value."""
    while True:
        run["load_wait"] += wait()
        refused, value = attempt()
        if not refused:
            return False, value
        run["refusals"] += 1
        if budget.load_budget <= 0:
            return True, value
        step = min(pause, budget.load_budget)
        time.sleep(step)
        budget.load_budget -= step
        run["load_wait"] += step
